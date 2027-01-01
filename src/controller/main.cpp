// V2T controller — the always-on process.
//
// Right Ctrl + Right Alt starts recording; press it again (or click the mic
// button) to stop, and the finished text is typed at the cursor.
//
// This process never loads the model. It watches the hotkey, captures the
// microphone into a buffer, shows the one mic button, and hands the audio to
// the worker process, which owns the model. When the model has been idle for
// `model_unload_seconds`, the worker exits and its memory goes back to the OS.
//
// State machine:
//
//   IDLE --hotkey--> RECORDING --hotkey--> DECODING --> TYPING --> IDLE
//              \--Esc--> CANCELLED ---------------------------------> IDLE
//
// The audio captured while the model is still loading is replayed into the
// live stream as soon as the model is ready, so nothing is lost and the user
// never waits for a load.
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/config.h"
#include "core/ipc.h"
#include "core/json.h"
#include "core/log.h"
#include "core/text.h"
#include "platform/win32/audio.h"
#include "platform/win32/hotkey.h"
#include "platform/win32/hotkey_dialog.h"
#include "platform/win32/mic_button.h"
#include "platform/win32/autostart.h"
#include "platform/win32/paths.h"
#include "platform/win32/tray.h"
#include "platform/win32/typing.h"
#include "platform/win32/ui.h"
#include "platform/win32/settings_dialog.h"
#include "platform/win32/words_dialog.h"
#include "platform/win32/worker_client.h"

namespace {

namespace json = pt::json;
namespace ipc = pt::ipc;

constexpr UINT WM_APP_TOGGLE = WM_APP + 1;
constexpr UINT WM_APP_STOP = WM_APP + 2;
constexpr UINT WM_APP_QUIT = WM_APP + 3;
constexpr UINT WM_APP_RESULT = WM_APP + 4;
constexpr UINT WM_APP_CANCEL = WM_APP + 5;
constexpr UINT WM_APP_TRIM = WM_APP + 6;
// "Type last text again": the timer that types once the window is back.
constexpr UINT_PTR kTypeAgainTimer = 2;
// --test-hooks only: WM_COPYDATA with this tag sets the last text (UTF-8).
constexpr ULONG_PTR kCopyDataLastText = 0x5632544C;  // 'V2TL'
// Keys for the Change hotkey window, from the hook thread (lParam: CapturedKeys*).
constexpr UINT WM_APP_HOTKEY_KEYS = WM_APP + 7;
constexpr UINT WM_APP_REFRESH_SETTINGS = WM_APP + 8;
// The take reached max_buffer_seconds (posted once by the audio thread).
constexpr UINT WM_APP_TAKE_LIMIT = WM_APP + 9;

struct CapturedKeys {
  std::vector<uint16_t> held;
  std::vector<uint16_t> peak;
  bool released = false;
};

bool file_exists(const std::string& path) {
  return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// V2T is a GUI-subsystem program, so it opens no console. When it is run from
// a terminal (--help, --render-icon, a startup error) borrow that terminal for
// stderr; a pipe the parent already gave us (the tests) is left as is.
void attach_parent_console() {
  const HANDLE current = GetStdHandle(STD_ERROR_HANDLE);
  if (current != nullptr && current != INVALID_HANDLE_VALUE) return;
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    std::freopen("CONOUT$", "w", stderr);
    std::freopen("CONOUT$", "w", stdout);
  }
}

// Shell integration (autostart, tray placement) happens only for a real
// install, never for the development build the tests drive.
bool g_shell_integration = false;

// Explorer broadcasts this after it restarts; the tray icon must be re-added.
UINT g_taskbar_created = 0;

enum class AppState { Idle, Recording, Decoding };

// What the worker thread hands back to the UI thread.
struct Result {
  bool ok = true;
  std::string text;     // the transcript (when ok)
  std::string error;    // the reason (when not ok)
};

// Everything the audio thread, the worker thread and the UI thread share.
struct Shared {  std::mutex mutex;
  std::condition_variable cv;

  std::vector<float> buffer;  // captured PCM, mono 16 kHz
  size_t sent = 0;            // how much of it the worker already has

  bool capturing = false;
  bool overflow = false;      // the buffer hit its cap
  bool start_requested = false;
  bool stop_requested = false;
  bool cancel_requested = false;
  bool quit_requested = false;

  std::chrono::steady_clock::time_point last_activity = std::chrono::steady_clock::now();
  std::atomic<AppState> state{AppState::Idle};
};

Shared g_shared;
HWND g_window = nullptr;
pt::Config g_config;
pt::win32::HotkeyListener g_hotkey;
pt::win32::AudioCapture g_audio;
pt::win32::MicButton g_mic;
pt::win32::TrayIcon g_tray;
pt::win32::HotkeyDialog g_hotkey_dialog;
std::string g_config_path;  // the file the tray menu's settings are written to
pt::win32::WordFixesDialog g_words_dialog;
pt::win32::SettingsDialog g_settings;
std::string g_last_text;          // what the last take typed, for "Type last text again"
HWND g_last_target = nullptr;     // the last window the user worked in (not ours, not the taskbar)
HWND g_type_again_target = nullptr;
HWINEVENTHOOK g_foreground_hook = nullptr;
bool g_test_hooks = false;
pt::win32::WorkerClient g_worker;
std::thread g_worker_thread;
std::string g_pipe_name;
bool g_worker_active = false;  // the worker process holds the model

// ---------------------------------------------------------------------------
// Audio capture -> buffer
// ---------------------------------------------------------------------------

// The input level, 0..1, used to tell "recording" from "audio is arriving".
std::atomic<float> g_input_level{0.0f};

// When did we last hear anything? Used to catch a microphone that is
// muted, unplugged, or pointed at a device that is not connected.
std::atomic<double> g_last_voice_time{0.0};
bool g_silence_reported = false;

void on_audio(const float* samples, size_t count) {
  // Root mean square of the chunk: cheap, and enough to show that the
  // microphone is picking you up.
  double sum = 0.0;
  for (size_t i = 0; i < count; ++i) {
    sum += static_cast<double>(samples[i]) * samples[i];
  }
  const float rms = count > 0 ? static_cast<float>(std::sqrt(sum / count)) : 0.0f;
  g_input_level = rms;
  if (rms > 0.002f) {
    g_last_voice_time = static_cast<double>(GetTickCount64());
  }

  bool reached_limit = false;
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    if (g_shared.overflow) return;  // the take is being stopped
    const size_t cap = static_cast<size_t>(g_config.max_buffer_seconds) * 16000;
    const size_t room = cap > g_shared.buffer.size() ? cap - g_shared.buffer.size() : 0;
    const size_t take = count < room ? count : room;
    g_shared.buffer.insert(g_shared.buffer.end(), samples, samples + take);
    if (take < count || g_shared.buffer.size() >= cap) {
      g_shared.overflow = true;
      reached_limit = true;
    }
  }
  g_shared.cv.notify_all();
  // Never drop speech silently: at the limit the take stops and is typed.
  // (Posted, not done here: this is the audio thread.)
  if (reached_limit) PostMessage(g_window, WM_APP_TAKE_LIMIT, 0, 0);
}

// ---------------------------------------------------------------------------
// Worker thread: owns the model process and the pipe
// ---------------------------------------------------------------------------

std::string worker_path() {
  return pt::win32::join_path(pt::win32::exe_dir(), "V2TWorker.exe");
}

// The engine DLL the worker loads. The engine folder sits next to the
// executable (shipped layout) or one level up (development layout).
std::string engine_dll_path() {
  std::string dir = g_config.engine_dir;
  if (dir.empty()) dir = pt::win32::join_path(pt::win32::exe_dir(), "engine");
  return pt::win32::join_path(dir, "transcribe.dll");
}

bool send_command(const std::string& command, std::string& reply) {
  const json::ValuePtr message = json::make_object();
  json::set(message, "cmd", json::make_string(command));
  std::string error;
  if (!g_worker.send_control(json::stringify(*message), error)) {
    PT_ERROR("cannot talk to the worker: " + error);
    return false;
  }
  if (!g_worker.read_control(reply, error)) {
    PT_ERROR("the worker stopped responding: " + error);
    return false;
  }
  return true;
}

std::string reply_text(const std::string& reply) {
  std::string error;
  const json::ValuePtr value = json::parse(reply, error);
  if (value == nullptr || !value->is_object()) return std::string();
  const json::Value* text = value->find("text");
  return text != nullptr ? text->as_string() : std::string();
}

// True when the reply says the command failed; the reason is in `error`.
bool reply_failed(const std::string& reply, std::string& error) {
  std::string parse_error;
  const json::ValuePtr value = json::parse(reply, parse_error);
  if (value == nullptr || !value->is_object()) {
    error = parse_error.empty() ? "malformed reply from the worker" : parse_error;
    return true;
  }
  const json::Value* ok = value->find("ok");
  if (ok != nullptr && ok->is_bool() && ok->as_bool()) return false;
  const json::Value* message = value->find("error");
  error = message != nullptr ? message->as_string() : "the worker reported a failure";
  return true;
}

// Sends everything the worker has not seen yet.
//
// The copy happens under the lock, but the pipe write does NOT: holding the
// lock across a blocking write deadlocks the microphone callback (which needs
// the same lock to append samples).
bool flush_audio() {
  std::vector<float> chunk;
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    if (g_shared.sent >= g_shared.buffer.size()) return true;
    chunk.assign(g_shared.buffer.begin() + static_cast<long>(g_shared.sent),
                  g_shared.buffer.end());
    g_shared.sent = g_shared.buffer.size();
  }

  std::string error;
  if (!g_worker.send_audio(chunk.data(), chunk.size(), error)) {
    PT_ERROR("cannot send audio to the worker: " + error);
    return false;
  }
  return true;
}

void post_result(bool ok, const std::string& text, const std::string& error) {
  auto* result = new Result();
  result->ok = ok;
  result->text = text;
  result->error = error;
  PostMessage(g_window, WM_APP_RESULT, 0, reinterpret_cast<LPARAM>(result));
}

void worker_thread_main() {
  while (true) {
    {
      std::unique_lock<std::mutex> lock(g_shared.mutex);
      g_shared.cv.wait_for(lock, std::chrono::milliseconds(500), [] {
        return g_shared.start_requested || g_shared.stop_requested ||
               g_shared.quit_requested ||
               (g_shared.capturing && g_shared.sent < g_shared.buffer.size());
      });

      if (g_shared.quit_requested) break;

      // Idle timer: the worker keeps the model between takes, and exits once
      // nothing has happened for model_unload_seconds.
      if (!g_shared.start_requested && !g_shared.stop_requested && g_worker_active &&
          !g_shared.capturing) {
        // Never unload the model while the user is still talking: that would
        // destroy the take in progress.
        const auto idle = std::chrono::steady_clock::now() - g_shared.last_activity;
        if (idle >= std::chrono::seconds(g_config.model_unload_seconds)) {
          lock.unlock();
          std::string reply;
          send_command("shutdown", reply);
          g_worker.stop();
          g_worker_active = false;
          PT_INFO("the model was idle; the worker exited");
          continue;
        }
      }
    }

    if (g_shared.start_requested) {
      std::unique_lock<std::mutex> lock(g_shared.mutex);
      g_shared.start_requested = false;

      // The worker keeps the model between takes (it exits when the model
      // goes idle). Reusing it means the second take starts instantly —
      // no process spawn, no model load, no gigabyte of re-allocation.
      if (!g_worker.is_running()) {
        std::string error;
        if (!g_worker.start(worker_path(), g_pipe_name, g_config.backend, engine_dll_path(),
                            error)) {
          PT_ERROR("cannot start the worker: " + error);
          lock.unlock();
          post_result(false, std::string(), error);
          continue;
        }
        g_worker_active = true;
        lock.unlock();

        // Load the model. The audio keeps accumulating in the buffer meanwhile.
        const json::ValuePtr load = json::make_object();
        json::set(load, "cmd", json::make_string("load"));
        json::set(load, "model", json::make_string(g_config.model_path));
        std::string reply;
        if (!g_worker.send_control(json::stringify(*load), error) ||
            !g_worker.read_control(reply, error)) {
          PT_ERROR("the worker did not load the model: " + error);
          post_result(false, std::string(), error);
          continue;
        }
        std::string reason;
        if (reply_failed(reply, reason)) {
          PT_ERROR("the worker could not load the model: " + reason);
          post_result(false, std::string(), reason);
          continue;
        }
        PT_INFO("model ready");
      } else {
        lock.unlock();
        PT_INFO("reusing the worker (the model is already loaded)");
      }

      std::string begin_reply;
      std::string reason;
      if (!send_command("begin", begin_reply) || reply_failed(begin_reply, reason)) {
        post_result(false, std::string(), "the worker refused to start the stream");
        continue;
      }

      // Catch-up: everything captured while the model was loading goes in now.
      flush_audio();
      continue;
    }

    if (g_shared.stop_requested) {
      bool cancelled = false;
      {
        std::lock_guard<std::mutex> lock(g_shared.mutex);
        g_shared.stop_requested = false;
        cancelled = g_shared.cancel_requested;
        g_shared.cancel_requested = false;
      }

      if (cancelled) {
        // The take is discarded: drop the audio and reset the stream.
        {
          std::lock_guard<std::mutex> lock(g_shared.mutex);
          g_shared.buffer.clear();
          g_shared.sent = 0;
        }
        std::string reply;
        if (g_worker_active) send_command("reset", reply);
        post_result(true, std::string(), std::string());
        continue;
      }

      std::string reply;
      std::string text;
      if (g_worker_active) {
        flush_audio();
        if (send_command("finalize", reply)) {
          std::string reason;
          if (!reply_failed(reply, reason)) text = reply_text(reply);
        }
        if (text.empty()) {
          // The stream found nothing: fall back to a one-shot decode of the
          // same audio (Handy does the same). The worker already has the
          // audio, so nothing is sent twice.
          PT_INFO("the live stream produced no text; falling back to a batch decode");
          if (send_command("batch", reply)) {
            std::string reason;
            if (!reply_failed(reply, reason)) text = reply_text(reply);
          }
        }
      }

      {
        std::lock_guard<std::mutex> lock(g_shared.mutex);
        g_shared.last_activity = std::chrono::steady_clock::now();
      }
      post_result(true, text, std::string());
      continue;
    }

    // New audio to send. Only once the take has been handed over: while the
    // microphone is still opening, the worker has no stream to put it in.
    bool capturing = false;
    {
      std::lock_guard<std::mutex> lock(g_shared.mutex);
      capturing = g_shared.capturing && !g_shared.start_requested;
    }
    if (capturing) flush_audio();
  }

  g_worker.stop();
  g_worker_active = false;
}

// ---------------------------------------------------------------------------
// UI thread
// ---------------------------------------------------------------------------

// The tray icon mirrors the app state, so a glance at the notification area
// tells you whether V2T is alive and what it is doing.
void set_tray(pt::win32::TrayState state, const std::string& tooltip) {
  g_tray.set_state(state, tooltip);
}

// Gives memory back to Windows between takes. The audio buffer is released
// (clear() keeps its capacity: ~4 MB a minute of speech), and the working set
// is trimmed so the always-on controller does not sit on pages it touched
// once while recording or drawing. They fault back in cheaply when needed.
void release_take_memory() {
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    if (g_shared.state == AppState::Idle) {
      std::vector<float>().swap(g_shared.buffer);
      g_shared.sent = 0;
    }
  }
  SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                           static_cast<SIZE_T>(-1));
}

void refresh_settings();  // the Settings window shows the new state

std::string describe_hotkey(const std::vector<std::string>& names) {
  std::vector<uint16_t> codes;
  for (const std::string& name : names) codes.push_back(pt::win32::key_code_from_name(name));
  return pt::win32::describe_keys(codes);
}

// "Change hotkey..." in the tray menu: capture a new combination, then apply
// it at once and write it to config.json.
void open_hotkey_dialog() {
  if (g_shared.state != AppState::Idle || g_hotkey_dialog.is_open()) return;

  const bool opened = g_hotkey_dialog.open(
      describe_hotkey(g_config.hotkey),
      [](bool saved, const std::vector<uint16_t>& keys) {
        g_hotkey.end_capture();
        if (saved) {
          std::vector<std::string> names;
          for (uint16_t key : keys) names.push_back(pt::win32::key_name_from_code(key));
          std::string error;
          if (!g_hotkey.set_combo(names, error)) {
            PT_ERROR("cannot use the new hotkey: " + error);
          } else {
            g_config.hotkey = names;
            if (!pt::set_config_hotkey(g_config_path, names, error)) {
              PT_ERROR("the new hotkey works now but was not saved: " + error);
            }
            PT_INFO("hotkey changed to " + describe_hotkey(names));
            refresh_settings();
          }
        }
        PostMessage(g_window, WM_APP_TRIM, 0, 0);
      });
  if (!opened) {
    PT_ERROR("cannot open the hotkey window");
    return;
  }
  // From here every key goes to the window, not to dictation or other apps.
  // The hook runs on its own thread; the window lives on this one.
  g_hotkey.begin_capture([](const std::vector<uint16_t>& held, const std::vector<uint16_t>& peak,
                            bool released) {
    auto* keys = new CapturedKeys{held, peak, released};
    if (!PostMessage(g_window, WM_APP_HOTKEY_KEYS, 0, reinterpret_cast<LPARAM>(keys))) {
      delete keys;
    }
  });
}

void apply_filler_rules(const std::string& raw, std::string& text) {
  text = raw;
  if (g_config.filler_removal) {
    text = pt::remove_filler_words(text, g_config.filler_words);
  }
  text = pt::tidy_whitespace(text);
  if (!g_config.word_fixes.empty()) {
    text = pt::tidy_whitespace(pt::apply_word_fixes(text, g_config.word_fixes));
  }
  text = pt::punctuate_ending(text, g_config.question_marks, g_config.full_stop);
  if (g_config.append_trailing_space) text = pt::append_trailing_space(text);
}

// ---------------------------------------------------------------------------
// Tray menu: settings and "Type last text again"
// ---------------------------------------------------------------------------

std::wstring widen(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed);
  return result;
}

// Windows the user did not type in: the taskbar, its flyouts, task switching,
// menus, and V2T's own windows.
bool is_typing_target(HWND window) {
  if (window == nullptr || !IsWindow(window)) return false;
  DWORD process = 0;
  GetWindowThreadProcessId(window, &process);
  if (process == GetCurrentProcessId()) return false;
  wchar_t name[128] = L"";
  GetClassNameW(window, name, 128);
  static const wchar_t* const kSkip[] = {
      L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow",
      L"TopLevelWindowForOverflowXamlIsland", L"XamlExplorerHostIslandWindow",
      L"Windows.UI.Core.CoreWindow", L"ForegroundStaging", L"MultitaskingViewFrame",
      L"TaskSwitcherWnd", L"#32768", L"Progman", L"WorkerW"};
  for (const wchar_t* skip : kSkip) {
    if (lstrcmpW(name, skip) == 0) return false;
  }
  return true;
}

// Remembers the window the user is in, so "Type last text again" can go back
// to it after the tray menu took the focus. Runs on this thread, from the
// message loop, only when the foreground window changes.
void CALLBACK on_foreground_change(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG, DWORD,
                                   DWORD) {
  if (object == OBJID_WINDOW && is_typing_target(window)) g_last_target = window;
}

void type_again() {
  if (g_shared.state != AppState::Idle || g_last_text.empty()) return;
  HWND target = g_last_target;
  if (!is_typing_target(target)) {
    PT_ERROR("type again: the window you were typing in is gone");
    return;
  }
  g_type_again_target = target;
  // V2T is the foreground app right after its menu closes, which is what
  // allows it to hand the focus back.
  SetForegroundWindow(target);
  SetTimer(g_window, kTypeAgainTimer, 150, nullptr);
}

void finish_type_again() {
  KillTimer(g_window, kTypeAgainTimer);
  HWND target = g_type_again_target;
  g_type_again_target = nullptr;
  if (g_shared.state != AppState::Idle || g_last_text.empty() || target == nullptr) return;
  if (GetAncestor(GetForegroundWindow(), GA_ROOT) != GetAncestor(target, GA_ROOT)) {
    // Typing into whatever else has the focus would be worse than nothing.
    PT_ERROR("type again: could not bring the window back, so nothing was typed");
    return;
  }
  std::string error;
  if (!pt::win32::type_text(g_last_text, error)) {
    PT_ERROR("type again: " + error);
    return;
  }
  PT_INFO("typed again: " + g_last_text);
}

void set_setting(bool& field, bool value, const char* key, const char* what) {
  field = value;
  std::string error;
  if (!pt::set_config_bool(g_config_path, key, value, error)) {
    PT_ERROR(std::string(what) + " changed for now but was not saved: " + error);
  }
  PT_INFO(std::string(what) + (value ? " on" : " off"));
  refresh_settings();
}

void open_word_fixes() {
  const bool opened = g_words_dialog.open(
      g_config.word_fixes, [](const pt::win32::WordFixesDialog::Fixes& fixes) -> std::string {
        std::string error;
        if (!pt::set_config_word_fixes(g_config_path, fixes, error)) {
          PT_ERROR("cannot save the word fixes: " + error);
          return "Could not save to config.json: " + error;
        }
        g_config.word_fixes = fixes;
        PT_INFO("word fixes: " + std::to_string(fixes.size()));
        refresh_settings();
        return std::string();
      });
  if (!opened) PT_ERROR("cannot open the word fixes window");
}

pt::win32::SettingsView settings_view() {
  pt::win32::SettingsView view;
  view.hotkey = describe_hotkey(g_config.hotkey);
  view.question_marks = g_config.question_marks;
  view.full_stop = g_config.full_stop;
  view.word_fixes = g_config.word_fixes.size();
  view.idle = g_shared.state == AppState::Idle;
  return view;
}

void refresh_settings() {
  if (g_settings.is_open()) g_settings.refresh(settings_view());
}

// The tray menu's "Settings...": one window with everything the user can change.
void open_settings() {
  pt::win32::SettingsActions actions;
  actions.change_hotkey = [] { open_hotkey_dialog(); };
  actions.word_fixes = [] { open_word_fixes(); };
  actions.set_question_marks = [](bool on) {
    set_setting(g_config.question_marks, on, "question_marks", "question marks");
  };
  actions.set_full_stop = [](bool on) {
    set_setting(g_config.full_stop, on, "full_stop", "full stops");
  };
  // What drawing the window touched is not needed while waiting.
  actions.closed = [] { PostMessage(g_window, WM_APP_TRIM, 0, 0); };
  if (!g_settings.open(settings_view(), std::move(actions))) {
    PT_ERROR("cannot open the settings window");
  }
}

// Right-click on the tray icon: Type again, Settings... and Quit.
void show_tray_menu(HWND hwnd) {
  POINT point;
  GetCursorPos(&point);
  HMENU menu = CreatePopupMenu();

  // "Type again" with a preview of the last take; greyed when there is
  // nothing to type or a take is running.
  const std::string last = pt::tidy_whitespace(g_last_text);
  std::wstring label = L"Type again";
  if (!last.empty()) {
    std::wstring preview = widen(last);
    if (preview.size() > 40) preview = preview.substr(0, 40) + L"\u2026";
    std::wstring escaped;  // "&" would underline the next letter
    for (wchar_t c : preview) {
      if (c == L'&') escaped += L'&';
      escaped += c;
    }
    label += L": \u201C" + escaped + L"\u201D";
  }
  const bool can_type = !last.empty() && g_shared.state == AppState::Idle;
  AppendMenuW(menu, MF_STRING | (can_type ? 0 : MF_GRAYED), pt::win32::kTrayCommandTypeAgain,
              label.c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, pt::win32::kTrayCommandSettings, L"Settings...");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, pt::win32::kTrayCommandQuit, L"Quit V2T");
  SetMenuDefaultItem(menu, pt::win32::kTrayCommandSettings, FALSE);
  pt::win32::ui::use_themed_menus();
  SetForegroundWindow(hwnd);
  TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, point.x, point.y, 0, hwnd, nullptr);
  DestroyMenu(menu);
}

void start_dictation() {
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    g_shared.buffer.clear();
    g_shared.sent = 0;
    g_shared.overflow = false;
  }

  // The microphone first: without one there is nothing to transcribe, so the
  // model must not be loaded (~1.1 GB).
  std::string error;
  if (!g_audio.start(&on_audio, g_config.microphone, error)) {
    PT_ERROR("cannot start the microphone: " + error);
    g_shared.state = AppState::Idle;
    set_tray(pt::win32::TrayState::Error, "V2T — no microphone");
    g_mic.show(g_config.mic_button_edge, error);
    g_mic.set_state(pt::win32::MicButtonState::Attention, error);
    return;
  }

  // The microphone is open: now ask the worker thread for the model. Audio
  // that arrives before it is ready waits in the buffer.
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    g_shared.capturing = true;
    g_shared.start_requested = true;
    g_shared.last_activity = std::chrono::steady_clock::now();
  }
  g_shared.cv.notify_all();
  g_last_voice_time = static_cast<double>(GetTickCount64());
  g_silence_reported = false;
  g_shared.state = AppState::Recording;
  set_tray(pt::win32::TrayState::Recording, "V2T — recording");
  std::string show_error;
  if (!g_mic.show(g_config.mic_button_edge, show_error)) {
    PT_ERROR("cannot show the mic button: " + show_error);
  }
  g_mic.set_state(pt::win32::MicButtonState::Idle, "recording");
  PT_INFO("recording started");
  refresh_settings();
}

void stop_dictation(bool cancelled) {
  if (g_shared.state != AppState::Recording) return;

  g_audio.stop();
  g_input_level = 0.0f;
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    g_shared.capturing = false;
    g_shared.stop_requested = true;
    g_shared.cancel_requested = cancelled;
  }
  g_shared.cv.notify_all();

  g_shared.state = AppState::Decoding;
  set_tray(pt::win32::TrayState::Working, cancelled ? "V2T — cancelled" : "V2T — transcribing");
  g_mic.set_state(pt::win32::MicButtonState::Working, cancelled ? "cancelled" : "transcribing");
  refresh_settings();
}

void type_result(const std::string& text) {
  std::string final_text;
  apply_filler_rules(text, final_text);

  std::string error;
  if (!pt::win32::type_text(final_text, error)) {
    PT_ERROR("cannot type the text: " + error);
    g_mic.set_state(pt::win32::MicButtonState::Attention, error);
    return;
  }
  if (g_config.auto_submit) {
    pt::win32::press_enter(error);
  }
  g_last_text = final_text;
  PT_INFO("typed: " + final_text);
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param) {
  if (g_taskbar_created != 0 && message == g_taskbar_created) {
    PT_INFO("the taskbar was recreated; adding the tray icon again");
    g_tray.readd();
    return 0;
  }
  switch (message) {
    case WM_APP_TOGGLE:
      if (g_shared.state == AppState::Idle) {
        start_dictation();
      } else if (g_shared.state == AppState::Recording) {
        stop_dictation(false);
      }
      return 0;

    case WM_APP_STOP:
      stop_dictation(false);
      return 0;

    case WM_APP_TAKE_LIMIT:
      if (g_shared.state == AppState::Recording) {
        const int minutes = g_config.max_buffer_seconds / 60;
        const std::string limit = minutes >= 1 ? std::to_string(minutes) + "-minute"
                                               : std::to_string(g_config.max_buffer_seconds) +
                                                     "-second";
        PT_INFO("the take reached the " + limit + " limit; stopping and typing it");
        stop_dictation(false);
        g_tray.notify("V2T stopped at the " + limit + " limit",
                      "Everything up to now is being typed. Press the hotkey to go on.");
      }
      return 0;

    case WM_APP_CANCEL:
      stop_dictation(true);
      return 0;

    case WM_APP_QUIT:
      PostQuitMessage(0);
      return 0;

    case WM_APP_RESULT: {
      std::unique_ptr<Result> result(reinterpret_cast<Result*>(l_param));
      if (result == nullptr) return 0;

      g_shared.state = AppState::Idle;
      g_audio.stop();
      set_tray(pt::win32::TrayState::Waiting, "V2T — waiting for the hotkey");
      // Once this handler has typed the text, give the take's memory back.
      PostMessage(g_window, WM_APP_TRIM, 0, 0);
      // After this message is handled the take is typed: show it in Settings.
      PostMessage(g_window, WM_APP_REFRESH_SETTINGS, 0, 0);

      if (!result->ok) {
        // Something went wrong (no microphone, no model, ...): say so on the
        // button and stay idle.
        PT_ERROR(result->error);
        set_tray(pt::win32::TrayState::Error, "V2T — " + result->error);
        g_mic.show(g_config.mic_button_edge, result->error);
        g_mic.set_state(pt::win32::MicButtonState::Attention, result->error);
        return 0;
      }

      if (result->text.empty()) {
        g_mic.hide();
        PT_INFO("nothing was transcribed");
        return 0;
      }

      g_mic.hide();
      type_result(result->text);
      return 0;
    }

    case pt::win32::kTrayCallbackMessage: {
      // Left click toggles dictation, right click opens the menu.
      if (LOWORD(l_param) == WM_RBUTTONUP || LOWORD(l_param) == WM_CONTEXTMENU) {
        show_tray_menu(hwnd);
      } else if (LOWORD(l_param) == WM_LBUTTONDBLCLK) {
        PostMessage(g_window, WM_APP_TOGGLE, 0, 0);
      }
      return 0;
    }

    case WM_COMMAND:
      if (LOWORD(w_param) == pt::win32::kTrayCommandQuit) {
        PostQuitMessage(0);
      } else if (LOWORD(w_param) == pt::win32::kTrayCommandHotkey) {
        open_hotkey_dialog();
      } else if (LOWORD(w_param) == pt::win32::kTrayCommandWordFixes) {
        open_word_fixes();
      } else if (LOWORD(w_param) == pt::win32::kTrayCommandSettings) {
        open_settings();
      } else if (LOWORD(w_param) == pt::win32::kTrayCommandQuestionMarks) {
        set_setting(g_config.question_marks, !g_config.question_marks, "question_marks",
                    "question marks");
      } else if (LOWORD(w_param) == pt::win32::kTrayCommandFullStop) {
        set_setting(g_config.full_stop, !g_config.full_stop, "full_stop", "full stops");
      } else if (LOWORD(w_param) == pt::win32::kTrayCommandTypeAgain) {
        type_again();
      }
      return 0;

    case WM_COPYDATA: {
      // Tests only (--test-hooks): set the last text without a real take.
      const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(l_param);
      if (!g_test_hooks || data == nullptr || data->dwData != kCopyDataLastText) return FALSE;
      g_last_text.assign(static_cast<const char*>(data->lpData), data->cbData);
      refresh_settings();
      return TRUE;
    }

    case WM_APP_TRIM:
      release_take_memory();
      return 0;

    case WM_APP_REFRESH_SETTINGS:
      refresh_settings();
      return 0;

    case WM_APP_HOTKEY_KEYS: {
      std::unique_ptr<CapturedKeys> keys(reinterpret_cast<CapturedKeys*>(l_param));
      // A message posted just before the window closed is simply dropped.
      if (keys != nullptr && g_hotkey_dialog.is_open()) {
        g_hotkey_dialog.on_keys(keys->held, keys->peak, keys->released);
      }
      return 0;
    }

    case WM_TIMER:
      if (w_param == kTypeAgainTimer) {
        finish_type_again();
        return 0;
      }
      if (g_shared.state == AppState::Recording) {
        // Green while the microphone is picking you up, grey when it is not.
        const bool loud = g_input_level.load() > 0.008f;
        g_mic.set_state(loud ? pt::win32::MicButtonState::Active
                             : pt::win32::MicButtonState::Idle,
                        loud ? "listening" : "recording");

        // A microphone that never delivers anything is the one failure that
        // is invisible otherwise: say so instead of transcribing silence.
        const double now = static_cast<double>(GetTickCount64());
        const double since_voice = now - g_last_voice_time.load();
        if (since_voice > 4000.0) {
          if (!g_silence_reported) {
            g_silence_reported = true;
            PT_ERROR("no sound from the microphone — check the input device "
                     "(Windows Settings > System > Sound > Input) and that it is not muted");
          }
          set_tray(pt::win32::TrayState::Error,
                   "V2T — no sound from the microphone");
          g_mic.set_state(pt::win32::MicButtonState::Attention,
                          "no sound from the microphone");
        } else if (loud && g_tray.state_is_error()) {
          g_silence_reported = false;
          set_tray(pt::win32::TrayState::Recording, "V2T — recording");
        }
      }
      // The tray's bars follow the voice while recording, its dots pulse
      // while decoding; in any other state this returns without drawing.
      g_tray.animate(g_input_level.load());

      // Once per install: lift the icon out of the "^" overflow so the state
      // is visible beside the language and network icons.
      if (g_shell_integration) {
        switch (g_tray.promote_step()) {
          case pt::win32::TrayPromotion::Pending:
            break;
          case pt::win32::TrayPromotion::Promoted:
            PT_INFO("tray icon set to always show on the taskbar");
            g_tray.readd();  // so Explorer applies it now, not at next sign-in
            g_shell_integration = false;
            break;
          case pt::win32::TrayPromotion::UserChoice:
            g_shell_integration = false;  // shown or hidden by the user: theirs
            break;
          case pt::win32::TrayPromotion::GaveUp:
            PT_INFO("could not set the tray icon to always show; "
                    "pin it from the ^ overflow instead");
            g_shell_integration = false;
            break;
        }
      }
      return 0;

    case WM_SETTINGCHANGE:
      // Light/dark mode switched: the tray glyph flips between black and white.
      g_tray.refresh_theme();
      return 0;

    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;

    default:
      break;
  }
  return DefWindowProcW(hwnd, message, w_param, l_param);
}

// --capture-check: records from the real microphone for a moment, stops, and
// checks that what arrived is exactly what was recorded. It guards the bug
// where stopping replayed stale buffers: waveIn hands back every queued
// buffer on stop, and delivering their full length instead of the bytes
// actually recorded fed the last ~1 s of speech to the model twice (the
// final words came out repeated).
int capture_check() {
  std::mutex mutex;
  std::vector<std::vector<float>> chunks;
  pt::win32::AudioCapture capture;
  std::string error;
  const ULONGLONG start = GetTickCount64();
  if (!capture.start(
          [&](const float* samples, size_t count) {
            std::lock_guard<std::mutex> lock(mutex);
            chunks.emplace_back(samples, samples + count);
          },
          g_config.microphone, error)) {
    std::fprintf(stderr, "capture-check: cannot start the microphone: %s\n", error.c_str());
    return 1;
  }
  Sleep(1600);  // stop mid-buffer, the way a real take ends
  capture.stop();
  const double elapsed_s = static_cast<double>(GetTickCount64() - start) / 1000.0;

  size_t total = 0;
  int repeated = 0;
  for (size_t i = 0; i < chunks.size(); ++i) {
    total += chunks[i].size();
    // Digital silence repeats legitimately; only real sound can prove a replay.
    bool silent = true;
    for (float s : chunks[i]) silent = silent && s == 0.0f;
    if (silent) continue;
    for (size_t j = 0; j < i; ++j) {
      if (chunks[j].size() == chunks[i].size() && chunks[j] == chunks[i]) {
        ++repeated;
        break;
      }
    }
  }
  const double delivered_s = static_cast<double>(total) / 16000.0;
  std::fprintf(stderr,
               "capture-check: %zu chunks, %.2f s delivered in %.2f s of recording, "
               "%d chunk(s) delivered twice\n",
               chunks.size(), delivered_s, elapsed_s, repeated);
  // Delivered audio can never exceed the time spent recording.
  const bool ok = repeated == 0 && delivered_s <= elapsed_s + 0.05;
  std::fprintf(stderr, "capture-check: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  // Without this Windows draws everything at 100 % and stretches it: blurry
  // text on a scaled display. Must run before the first window exists.
  SetProcessDPIAware();
  attach_parent_console();
  const std::string exe_dir = pt::win32::exe_dir();

  // The config lives next to the executable; the development layout has it
  // one level up (build/ next to the project root). --config overrides it.
  std::string config_path = pt::win32::join_path(exe_dir, "config.json");
  if (!file_exists(config_path)) {
    const std::string parent = pt::win32::join_path(exe_dir, "..\\config.json");
    if (file_exists(parent)) config_path = parent;
  }
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--config" && i + 1 < argc) {
      config_path = argv[++i];
    } else if (arg == "--render-icon") {
      // Writes the mic button to a BMP so the icon can be checked without a
      // screenshot.
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for --render-icon\n");
        return 2;
      }
      const std::string output = argv[++i];
      pt::win32::MicButton button;
      if (!button.render_to_file(output, pt::win32::MicButtonState::Active)) {
        std::fprintf(stderr, "error: cannot write %s\n", output.c_str());
        return 1;
      }
      std::fprintf(stderr, "wrote %s\n", output.c_str());

      // The four tray icons next to it, for a dark and a light taskbar.
      const pt::win32::TrayState states[] = {
          pt::win32::TrayState::Waiting, pt::win32::TrayState::Recording,
          pt::win32::TrayState::Working, pt::win32::TrayState::Error};
      const char* names[] = {"waiting", "recording", "working", "error"};
      for (int light = 0; light < 2; ++light) {
        for (int t = 0; t < 4; ++t) {
          const std::string path =
              output + "." + names[t] + (light ? ".light" : "") + ".bmp";
          if (!pt::win32::render_tray_icon(path, states[t], light != 0)) {
            std::fprintf(stderr, "error: cannot write %s\n", path.c_str());
            return 1;
          }
          std::fprintf(stderr, "wrote %s\n", path.c_str());
        }
      }
      return 0;
    } else if (arg == "--capture-check") {
      return capture_check();
    } else if (arg == "--test-hooks") {
      g_test_hooks = true;
    } else if (arg == "--help" || arg == "-h") {
      std::fprintf(stderr,
                   "V2T controller\n"
                   "  --config <path>    configuration file (default: config.json next to the exe)\n"
                   "  --render-icon <bmp>  write the mic button and the tray icons to bitmaps and exit\n");
      return 0;
    }
  }

  std::string config_error;
  pt::load_config(config_path, g_config, config_error);
  g_config_path = config_path;
  if (!config_error.empty()) {
    std::fprintf(stderr, "note: %s\n", config_error.c_str());
  }
  if (g_config.model_path.empty()) {
    std::fprintf(stderr,
                 "error: no model_path in %s\n"
                 "       set it to your Parakeet GGUF, for example:\n"
                 "       \"model_path\": \"C:/Users/.../parakeet-unified-en-0.6b-Q8_0.gguf\"\n",
                 config_path.c_str());
    return 2;
  }
  if (g_config.engine_dir.empty()) {
    // Next to the exe in a release, one level up when run from build/.
    g_config.engine_dir = pt::win32::join_path(exe_dir, "engine");
    const std::string parent = pt::win32::join_path(exe_dir, "..\\engine");
    if (!file_exists(pt::win32::join_path(g_config.engine_dir, "transcribe.dll")) &&
        file_exists(pt::win32::join_path(parent, "transcribe.dll"))) {
      g_config.engine_dir = parent;
    }
  }

  // The log lives in a folder next to the executable.
  const std::string log_path = pt::win32::join_path(exe_dir, g_config.log_path);
  const size_t slash = log_path.find_last_of("\\/");
  if (slash != std::string::npos) {
    CreateDirectoryA(log_path.substr(0, slash).c_str(), nullptr);
  }
  pt::log_set_file(log_path);
  pt::log_set_level(pt::LogLevel::Info);
  PT_INFO("V2T controller starting");

  // One controller per sign-in session. With autostart, launching it by hand
  // would otherwise give two keyboard hooks that both react to the hotkey and
  // type the text twice. The handle lives until the process exits.
  const HANDLE single_instance =
      CreateMutexW(nullptr, FALSE, L"Local\\V2T.Controller.SingleInstance");
  if (single_instance != nullptr && GetLastError() == ERROR_ALREADY_EXISTS) {
    PT_INFO("V2T is already running; this copy exits");
    std::fprintf(stderr, "V2T is already running (see its tray icon)\n");
    return 0;
  }

  // Start with Windows. Task Manager > Startup apps turns it off; that choice
  // lives in Explorer's StartupApproved key, which V2T never touches.
  g_shell_integration = !pt::win32::is_development_build();
  if (g_shell_integration) {
    std::string outcome;
    std::string autostart_error;
    if (pt::win32::register_autostart(outcome, autostart_error)) {
      PT_INFO("start with Windows: " + outcome);
    } else {
      PT_ERROR("cannot register to start with Windows: " + autostart_error);
    }
  } else {
    PT_INFO("development build: not registering autostart or changing tray settings");
  }
  g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

  // A hidden message window: the hotkey hook and the mic button talk to it.
  WNDCLASSEXW window_class;
  ZeroMemory(&window_class, sizeof(window_class));
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = &window_proc;
  window_class.hInstance = GetModuleHandleW(nullptr);
  window_class.lpszClassName = L"V2TController";
  RegisterClassExW(&window_class);

  g_window = CreateWindowExW(0, L"V2TController", L"", WS_OVERLAPPEDWINDOW, 0, 0, 1, 1,
                             nullptr, nullptr, window_class.hInstance, nullptr);
  if (g_window == nullptr) {
    std::fprintf(stderr, "error: cannot create the controller window\n");
    return 1;
  }

  // Right Ctrl + Right Alt toggles dictation; Esc cancels the take.
  g_hotkey.set_callbacks(
      [] { PostMessage(g_window, WM_APP_TOGGLE, 0, 0); },
      [] { PostMessage(g_window, WM_APP_CANCEL, 0, 0); });
  std::string hotkey_error;
  if (!g_hotkey.start(g_config.hotkey, g_config.cancel_key, hotkey_error)) {
    std::fprintf(stderr, "error: %s\n", hotkey_error.c_str());
    return 1;
  }

  // Tell the user up front which microphone will be used, and complain now
  // if the configured one does not exist.
  {
    const std::vector<std::string> devices = pt::win32::AudioCapture::device_names();
    std::string list;
    for (const std::string& name : devices) list += name + ", ";
    if (devices.empty()) {
      PT_ERROR("no capture device found — check Windows Settings > System > Sound > Input");
    } else {
      PT_INFO("capture devices: " + list);
      if (!g_config.microphone.empty()) {
        bool found = false;
        for (const std::string& name : devices) {
          if (name.find(g_config.microphone) != std::string::npos) found = true;
        }
        if (!found) {
          PT_ERROR("no microphone matching '" + g_config.microphone +
                   "' (available: " + list + ")");
        }
      }
    }
  }

  // The tray icon: the app's permanent, glanceable presence.
  {
    std::string tray_error;
    if (!g_tray.create(g_window, "V2T — waiting for the hotkey", tray_error)) {
      PT_ERROR("cannot create the tray icon: " + tray_error);
    } else {
      PT_INFO("tray icon created");
    }
  }

  // The mic button: click stops the recording, right-click quits.
  g_mic.set_callbacks(
      [] { PostMessage(g_window, WM_APP_STOP, 0, 0); },
      [] { PostMessage(g_window, WM_APP_QUIT, 0, 0); });

  // 10 Hz is plenty for the level meter and costs nothing.
  SetTimer(g_window, 1, 100, nullptr);
  // Start-up touched pages that idle never needs again.
  PostMessage(g_window, WM_APP_TRIM, 0, 0);

  g_pipe_name = "v2t-" + std::to_string(GetCurrentProcessId());
  g_worker_thread = std::thread(worker_thread_main);

  // Follow the window the user types in, for "Type last text again".
  g_last_target = is_typing_target(GetForegroundWindow()) ? GetForegroundWindow() : nullptr;
  g_foreground_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                      &on_foreground_change, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (g_words_dialog.pre_translate(&message)) continue;
    if (g_settings.pre_translate(&message)) continue;
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  if (g_foreground_hook != nullptr) UnhookWinEvent(g_foreground_hook);

  PT_INFO("shutting down");
  g_tray.destroy();
  g_audio.stop();
  {
    std::lock_guard<std::mutex> lock(g_shared.mutex);
    g_shared.quit_requested = true;
  }
  g_shared.cv.notify_all();
  if (g_worker_thread.joinable()) g_worker_thread.join();
  g_hotkey.stop();
  return 0;
}

// Global hotkey detection.
//
// Uses a low-level keyboard hook (WH_KEYBOARD_LL) because RegisterHotKey
// cannot tell right Ctrl from left Ctrl — and Right Ctrl + Right Alt is the
// combo this app uses.
//
// The same hook also records a new hotkey for the "Change hotkey" dialog
// (capture mode): while capturing it reports every key and swallows it, so
// the keys pressed to choose a hotkey neither toggle dictation nor reach
// another program (no Start menu on Win, no menu bar on Alt).
//
// The hook runs on its own thread, which does nothing else. Windows makes every
// key press on the system wait for each low-level hook, and drops the event for
// a hook whose thread is busy past a timeout. When the hook lived on the UI
// thread, opening the microphone (waveInOpen: 0.2-0.5 s) held the keyboard up,
// a key release could be dropped, and the next hotkey press did nothing.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace pt {
namespace win32 {

// Maps a key name ("rctrl", "ralt", "a", "f5", "space", ...) to a virtual key
// code. Returns 0 when the name is unknown.
uint16_t key_code_from_name(const std::string& name);

// The config name of a virtual key code ("rctrl", "a", "f5"), or "" for a key
// the config cannot express.
std::string key_name_from_code(uint16_t code);

// What a person calls the key: "Right Ctrl", "A", "F5", "Space".
std::string key_display_name(uint16_t code);

// True for Ctrl, Alt, Shift and Win, either side.
bool key_is_modifier(uint16_t code);

class HotkeyListener {
 public:
  // `on_toggle` fires when the combo is pressed (press to start, press again
  // to stop). `on_cancel` fires when the cancel key is pressed. Both run on the
  // hook's thread: they must only post a message, never do the work.
  void set_callbacks(std::function<void()> on_toggle, std::function<void()> on_cancel) {
    on_toggle_ = std::move(on_toggle);
    on_cancel_ = std::move(on_cancel);
  }

  // Starts the hook thread and installs the hook. Call set_callbacks first.
  bool start(const std::vector<std::string>& combo, const std::string& cancel_key,
             std::string& err);
  void stop();

  // Replaces the combo while the hook is running.
  bool set_combo(const std::vector<std::string>& combo, std::string& err);

  // Capture mode. `on_change(held, peak, released)` runs on the hook's thread
  // (so it must only post a message) whenever the set of held keys changes: `held` is what is down now, in the
  // order it was pressed; `peak` is every key held during this press; and
  // `released` is true once everything is up again (then `peak` is the
  // finished combination). All keys are swallowed until end_capture().
  using CaptureSink = std::function<void(const std::vector<uint16_t>& held,
                                         const std::vector<uint16_t>& peak, bool released)>;
  void begin_capture(CaptureSink on_change);
  void end_capture();

 private:
  static LRESULT CALLBACK hook_proc(int code, WPARAM w_param, LPARAM l_param);

  // Both return true when the key is to be swallowed.
  bool on_key(uint16_t virtual_key, bool pressed);
  void handle_key(uint16_t virtual_key, bool pressed);
  void capture_key(uint16_t virtual_key, bool pressed);
  void thread_main(std::promise<std::string>* installed);

  std::thread thread_;
  unsigned long thread_id_ = 0;
  void* hook_ = nullptr;  // touched only by the hook thread

  // Shared between the hook thread and the UI thread.
  std::mutex mutex_;
  std::vector<uint16_t> combo_;
  uint16_t cancel_key_ = 0;
  std::vector<bool> combo_down_;  // as the hook last saw each key
  CaptureSink capture_;
  std::vector<uint16_t> held_;
  std::vector<uint16_t> peak_;

  // Set before the thread starts, read-only afterwards.
  std::function<void()> on_toggle_;
  std::function<void()> on_cancel_;
};

}  // namespace win32
}  // namespace pt

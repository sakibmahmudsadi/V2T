#include "platform/win32/hotkey.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace pt {
namespace win32 {
namespace {

struct KeyName {
  uint16_t code;
  const char* name;     // what config.json says
  const char* display;  // what the dialog shows
};

// Named keys. Letters, digits and F1-F24 are handled by code below. The
// side-specific modifiers are what the hook reports; the generic "ctrl",
// "alt" and "shift" are accepted in config.json and match either side.
const KeyName kKeys[] = {
    {VK_RCONTROL, "rctrl", "Right Ctrl"}, {VK_LCONTROL, "lctrl", "Left Ctrl"},
    {VK_CONTROL, "ctrl", "Ctrl"},         {VK_RMENU, "ralt", "Right Alt"},
    {VK_LMENU, "lalt", "Left Alt"},       {VK_MENU, "alt", "Alt"},
    {VK_RSHIFT, "rshift", "Right Shift"}, {VK_LSHIFT, "lshift", "Left Shift"},
    {VK_SHIFT, "shift", "Shift"},         {VK_LWIN, "lwin", "Left Win"},
    {VK_RWIN, "rwin", "Right Win"},       {VK_ESCAPE, "esc", "Esc"},
    {VK_SPACE, "space", "Space"},         {VK_RETURN, "enter", "Enter"},
    {VK_TAB, "tab", "Tab"},               {VK_BACK, "backspace", "Backspace"},
    {VK_INSERT, "insert", "Insert"},      {VK_DELETE, "delete", "Delete"},
    {VK_HOME, "home", "Home"},            {VK_END, "end", "End"},
    {VK_PRIOR, "pageup", "Page Up"},      {VK_NEXT, "pagedown", "Page Down"},
    {VK_UP, "up", "Up"},                  {VK_DOWN, "down", "Down"},
    {VK_LEFT, "left", "Left"},            {VK_RIGHT, "right", "Right"},
    {VK_CAPITAL, "capslock", "Caps Lock"}, {VK_APPS, "menu", "Menu"},
    {VK_PAUSE, "pause", "Pause"},         {VK_SCROLL, "scrolllock", "Scroll Lock"},
};

std::string lower(const std::string& value) {
  std::string out;
  out.reserve(value.size());
  for (char c : value) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return out;
}

// Does the configured key `wanted` match the key the hook saw?
bool key_matches(uint16_t wanted, uint16_t seen) {
  if (wanted == seen) return true;
  switch (wanted) {
    case VK_CONTROL: return seen == VK_LCONTROL || seen == VK_RCONTROL;
    case VK_MENU: return seen == VK_LMENU || seen == VK_RMENU;
    case VK_SHIFT: return seen == VK_LSHIFT || seen == VK_RSHIFT;
    default: return false;
  }
}

HotkeyListener* g_active = nullptr;

}  // namespace

uint16_t key_code_from_name(const std::string& raw) {
  const std::string name = lower(raw);
  for (const KeyName& key : kKeys) {
    if (name == key.name) return key.code;
  }
  if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') {
    return static_cast<uint16_t>('A' + (name[0] - 'a'));
  }
  if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') {
    return static_cast<uint16_t>(name[0]);
  }
  if (name.size() >= 2 && name[0] == 'f') {
    const int n = std::atoi(name.c_str() + 1);
    if (n >= 1 && n <= 24 && name == "f" + std::to_string(n)) {
      return static_cast<uint16_t>(VK_F1 + n - 1);
    }
  }
  return 0;
}

std::string key_name_from_code(uint16_t code) {
  for (const KeyName& key : kKeys) {
    if (code == key.code) return key.name;
  }
  if (code >= 'A' && code <= 'Z') return std::string(1, static_cast<char>('a' + (code - 'A')));
  if (code >= '0' && code <= '9') return std::string(1, static_cast<char>(code));
  if (code >= VK_F1 && code <= VK_F24) return "f" + std::to_string(code - VK_F1 + 1);
  return std::string();
}

std::string key_display_name(uint16_t code) {
  for (const KeyName& key : kKeys) {
    if (code == key.code) return key.display;
  }
  if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) {
    return std::string(1, static_cast<char>(code));
  }
  if (code >= VK_F1 && code <= VK_F24) return "F" + std::to_string(code - VK_F1 + 1);
  return "key " + std::to_string(code);
}

bool key_is_modifier(uint16_t code) {
  switch (code) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_LWIN: case VK_RWIN:
      return true;
    default:
      return false;
  }
}

// Is `wanted` held down right now? The asynchronous key state is kept by the
// system's input thread for every event, including ones this hook never saw.
// Inside the hook it is the state *before* the event being handled.
static bool key_is_down(uint16_t wanted) {
  return (GetAsyncKeyState(wanted) & 0x8000) != 0;
}

bool HotkeyListener::set_combo(const std::vector<std::string>& combo, std::string& err) {
  std::vector<uint16_t> codes;
  for (const std::string& name : combo) {
    const uint16_t code = key_code_from_name(name);
    if (code == 0) {
      err = "unknown key name in the hotkey: '" + name + "'";
      return false;
    }
    codes.push_back(code);
  }
  if (codes.empty()) {
    err = "the hotkey needs at least one key";
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  combo_ = codes;
  combo_down_.assign(combo_.size(), false);
  return true;
}

bool HotkeyListener::start(const std::vector<std::string>& combo,
                            const std::string& cancel_key, std::string& err) {
  if (!set_combo(combo, err)) return false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    cancel_key_ = key_code_from_name(cancel_key);
  }
  if (g_active != nullptr && g_active != this) {
    err = "another hotkey listener is already running";
    return false;
  }
  g_active = this;

  std::promise<std::string> installed;
  std::future<std::string> result = installed.get_future();
  thread_ = std::thread(&HotkeyListener::thread_main, this, &installed);
  err = result.get();
  if (!err.empty()) {
    thread_.join();
    g_active = nullptr;
    return false;
  }
  return true;
}

void HotkeyListener::thread_main(std::promise<std::string>* installed) {
  thread_id_ = GetCurrentThreadId();
  // Make sure this thread has a message queue before anyone posts WM_QUIT.
  MSG msg;
  PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
  // Key events wait on this thread: let it run ahead of ordinary work.
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

  hook_ = SetWindowsHookExA(WH_KEYBOARD_LL, &HotkeyListener::hook_proc,
                            GetModuleHandleA(nullptr), 0);
  if (hook_ == nullptr) {
    installed->set_value("cannot install the keyboard hook (Windows error " +
                         std::to_string(GetLastError()) + ")");
    return;
  }
  installed->set_value(std::string());

  // A low-level hook is called through this thread's message loop.
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    DispatchMessageW(&msg);
  }
  UnhookWindowsHookEx(static_cast<HHOOK>(hook_));
  hook_ = nullptr;
}

void HotkeyListener::stop() {
  if (thread_.joinable()) {
    PostThreadMessageW(thread_id_, WM_QUIT, 0, 0);
    thread_.join();
  }
  if (g_active == this) g_active = nullptr;
}

void HotkeyListener::begin_capture(CaptureSink on_change) {
  std::lock_guard<std::mutex> lock(mutex_);
  capture_ = std::move(on_change);
  held_.clear();
  peak_.clear();
}

void HotkeyListener::end_capture() {
  std::lock_guard<std::mutex> lock(mutex_);
  capture_ = nullptr;
  held_.clear();
  peak_.clear();
  combo_down_.assign(combo_.size(), false);
}

LRESULT CALLBACK HotkeyListener::hook_proc(int code, WPARAM w_param, LPARAM l_param) {
  if (code == HC_ACTION && g_active != nullptr) {
    const auto* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(l_param);
    const bool pressed = (w_param == WM_KEYDOWN || w_param == WM_SYSKEYDOWN);
    const bool released = (w_param == WM_KEYUP || w_param == WM_SYSKEYUP);
    if (info != nullptr && (pressed || released) &&
        g_active->on_key(static_cast<uint16_t>(info->vkCode), pressed)) {
      return 1;  // swallowed: choosing a hotkey must not type or trigger anything
    }
  }
  return CallNextHookEx(nullptr, code, w_param, l_param);
}

bool HotkeyListener::on_key(uint16_t virtual_key, bool pressed) {
  bool capturing = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    capturing = static_cast<bool>(capture_);
  }
  if (capturing) {
    capture_key(virtual_key, pressed);
    return true;
  }
  handle_key(virtual_key, pressed);
  return false;
}

void HotkeyListener::capture_key(uint16_t virtual_key, bool pressed) {
  std::vector<uint16_t> now;
  std::vector<uint16_t> peak;
  bool released = false;
  CaptureSink sink;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto held = std::find(held_.begin(), held_.end(), virtual_key);
    if (pressed) {
      if (held != held_.end()) return;  // auto-repeat: nothing changed
      held_.push_back(virtual_key);
      if (std::find(peak_.begin(), peak_.end(), virtual_key) == peak_.end()) {
        peak_.push_back(virtual_key);
      }
    } else {
      if (held == held_.end()) return;  // a key that was down before capture began
      held_.erase(held);
    }
    released = held_.empty();
    now = held_;
    peak = peak_;
    if (released) peak_.clear();
    sink = capture_;
  }
  // Outside the lock: the sink may end the capture.
  if (sink) sink(now, peak, released);
}

void HotkeyListener::handle_key(uint16_t virtual_key, bool pressed) {
  bool toggle = false;
  bool cancel = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (cancel_key_ != 0 && virtual_key == cancel_key_ && pressed) {
      cancel = true;
    } else {
      // The combo fires on the press that completes it. Whether the *other*
      // keys are down comes from the system's key state, not from what this
      // hook remembers: a release the hook never saw (dropped by Windows, or
      // swallowed by another program's hook) must not cost the next press.
      bool relevant = false;
      bool repeat = false;
      for (size_t i = 0; i < combo_.size(); ++i) {
        if (key_matches(combo_[i], virtual_key)) {
          relevant = true;
          // Auto-repeat: this hook saw the key go down and the system agrees
          // it was already down before this event. A missed release makes the
          // first condition stale but not the second.
          if (pressed && combo_down_[i] && key_is_down(virtual_key)) repeat = true;
          combo_down_[i] = pressed;
        }
      }
      if (relevant && pressed && !repeat) {
        toggle = true;
        for (size_t i = 0; i < combo_.size(); ++i) {
          if (!key_matches(combo_[i], virtual_key) && !key_is_down(combo_[i])) {
            toggle = false;
            break;
          }
        }
      }
    }
  }
  if (cancel && on_cancel_) on_cancel_();
  if (toggle && on_toggle_) on_toggle_();
}

}  // namespace win32
}  // namespace pt

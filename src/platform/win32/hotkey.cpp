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
  combo_ = codes;
  combo_down_.assign(combo_.size(), false);
  combo_was_down_ = false;
  return true;
}

bool HotkeyListener::start(const std::vector<std::string>& combo,
                            const std::string& cancel_key, std::string& err) {
  if (!set_combo(combo, err)) return false;
  cancel_key_ = key_code_from_name(cancel_key);

  HMODULE module = GetModuleHandleA(nullptr);
  hook_ = SetWindowsHookExA(WH_KEYBOARD_LL, &HotkeyListener::hook_proc, module, 0);
  if (hook_ == nullptr) {
    err = "cannot install the keyboard hook (Windows error " +
          std::to_string(GetLastError()) + ")";
    return false;
  }
  g_active = this;
  return true;
}

void HotkeyListener::stop() {
  if (hook_ != nullptr) {
    UnhookWindowsHookEx(static_cast<HHOOK>(hook_));
    hook_ = nullptr;
  }
  if (g_active == this) g_active = nullptr;
}

void HotkeyListener::begin_capture(CaptureSink on_change) {
  capture_ = std::move(on_change);
  held_.clear();
  peak_.clear();
}

void HotkeyListener::end_capture() {
  capture_ = nullptr;
  held_.clear();
  peak_.clear();
  // Whatever was held when capture began or ended is unknown; start clean so
  // a half-seen combo cannot fire on the next key.
  combo_down_.assign(combo_.size(), false);
  combo_was_down_ = false;
}

LRESULT CALLBACK HotkeyListener::hook_proc(int code, WPARAM w_param, LPARAM l_param) {
  if (code == HC_ACTION && g_active != nullptr) {
    const auto* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(l_param);
    if (info != nullptr) {
      const bool pressed = (w_param == WM_KEYDOWN || w_param == WM_SYSKEYDOWN);
      const bool released = (w_param == WM_KEYUP || w_param == WM_SYSKEYUP);
      if (g_active->capture_ && (pressed || released)) {
        g_active->capture_key(static_cast<uint16_t>(info->vkCode), pressed);
        return 1;  // swallowed: choosing a hotkey must not type or trigger anything
      }
      if (pressed || released) {
        g_active->handle_key(static_cast<int>(info->vkCode), pressed);
      }
    }
  }
  return CallNextHookEx(nullptr, code, w_param, l_param);
}

void HotkeyListener::capture_key(uint16_t virtual_key, bool pressed) {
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
  const bool released = held_.empty();
  // Copies: the sink may end the capture, which clears the members.
  const std::vector<uint16_t> now = held_;
  const std::vector<uint16_t> peak = peak_;
  if (released) peak_.clear();
  // Called through a copy: the sink may end the capture (Esc, Enter), which
  // resets capture_ while it would still be running.
  const CaptureSink sink = capture_;
  if (sink) sink(now, peak, released);
}

void HotkeyListener::handle_key(int virtual_key, bool pressed) {
  // Cancel key.
  if (cancel_key_ != 0 && virtual_key == cancel_key_ && pressed) {
    if (on_cancel_) on_cancel_();
    return;
  }

  const uint16_t seen = static_cast<uint16_t>(virtual_key);
  bool relevant = false;
  for (size_t i = 0; i < combo_.size(); ++i) {
    if (key_matches(combo_[i], seen)) {
      combo_down_[i] = pressed;
      relevant = true;
    }
  }
  if (!relevant) return;

  const bool all_down = std::all_of(combo_down_.begin(), combo_down_.end(),
                                    [](bool down) { return down; });
  if (all_down && !combo_was_down_) {
    combo_was_down_ = true;
    if (on_toggle_) on_toggle_();
  } else if (!all_down) {
    combo_was_down_ = false;
  }
}

}  // namespace win32
}  // namespace pt

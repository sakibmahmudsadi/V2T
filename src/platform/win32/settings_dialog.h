// The "Settings" window, opened from the tray menu.
//
// Everything the user can change in one place: the hotkey, the two
// punctuation switches, the word fixes, and "Type again" for the last take.
// The window only shows state and reports clicks; the controller does the
// work and calls refresh() when anything shown here changes.
#pragma once

#include <windows.h>

#include <cstddef>
#include <functional>
#include <string>

namespace pt {
namespace win32 {

struct SettingsView {
  std::string hotkey;          // "Right Ctrl + Right Alt"
  bool question_marks = true;
  bool full_stop = false;
  size_t word_fixes = 0;
  std::string last_text;       // "" when nothing was typed yet
  bool idle = true;            // no take running
};

struct SettingsActions {
  std::function<void()> change_hotkey;
  std::function<void()> word_fixes;
  std::function<void()> type_again;  // the window closes itself first
  std::function<void(bool)> set_question_marks;
  std::function<void(bool)> set_full_stop;
};

class SettingsDialog {
 public:
  // Opens the window (or brings it to the front when it is already open).
  bool open(const SettingsView& view, SettingsActions actions);
  bool is_open() const { return window_ != nullptr; }

  // Shows new state; does nothing when the window is closed.
  void refresh(const SettingsView& view);

  // Call from the message loop before TranslateMessage (Tab, Esc, Space).
  bool pre_translate(MSG* message);

  void close();

 private:
  static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param);

  HWND window_ = nullptr;
  HWND hotkey_label_ = nullptr;
  HWND hotkey_button_ = nullptr;
  HWND questions_ = nullptr;
  HWND full_stop_ = nullptr;
  HWND words_label_ = nullptr;
  HWND last_label_ = nullptr;
  HWND again_button_ = nullptr;
  HFONT font_ = nullptr;
  HFONT heading_font_ = nullptr;
  HBRUSH background_ = nullptr;
  SettingsActions actions_;
};

}  // namespace win32
}  // namespace pt

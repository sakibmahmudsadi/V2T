// The "Word fixes" window, opened from the tray menu.
//
// A list of word pairs: when the model writes the word on the left, V2T types
// the one on the right instead ("Jimini" -> "Gemini"). Every Add or Remove is
// applied and saved at once, so there is no Save button to forget; Close (or
// Esc) just closes. Enter adds, Tab moves between the fields.
#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "platform/win32/ui.h"

namespace pt {
namespace win32 {

class WordFixesDialog {
 public:
  using Fixes = std::vector<std::pair<std::string, std::string>>;
  // Runs after every change with the whole list. Returns "" when the list was
  // applied and saved, or a message to show in the window.
  using Changed = std::function<std::string(const Fixes& fixes)>;

  // Opens the window (or brings it to the front when it is already open).
  bool open(const Fixes& current, Changed changed);
  bool is_open() const { return window_ != nullptr; }

  // Call from the message loop before TranslateMessage: gives the window
  // dialog keys (Tab, Enter, Esc). Returns true when the message was used.
  bool pre_translate(MSG* message);

 private:
  static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param);

  void refill_list(int select);
  void on_add();
  void on_remove();
  void on_select();
  void update_buttons();
  void say(const std::string& text, bool problem);
  void draw_row(const DRAWITEMSTRUCT& item) const;
  void draw_scroll_mark() const;
  void close();

  HWND window_ = nullptr;
  HWND list_ = nullptr;
  HWND heard_ = nullptr;
  HWND typed_ = nullptr;
  HWND remove_button_ = nullptr;
  HWND status_ = nullptr;
  HWND empty_ = nullptr;
  ui::Skin skin_;
  Fixes fixes_;
  Changed changed_;
};

}  // namespace win32
}  // namespace pt

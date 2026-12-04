// The "Change hotkey" window, opened from the tray icon's menu.
//
// It shows what you are pressing, live, and when you let go it offers that
// combination. The keys themselves are captured by HotkeyListener's capture
// mode (the hook swallows them while the window is open); this window only
// displays them and validates the choice.
//
// A valid hotkey is 2 or 3 keys, never Esc (the cancel key), and either only
// modifiers (like Right Ctrl + Right Alt) or including Ctrl, Alt or Win —
// Shift + a letter is just typing a capital letter.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pt {
namespace win32 {

// Why a combination is not usable as a hotkey, or "" when it is.
std::string hotkey_problem(const std::vector<uint16_t>& keys);

// "Right Ctrl + Right Alt".
std::string describe_keys(const std::vector<uint16_t>& keys);

class HotkeyDialog {
 public:
  // `saved` is true and `keys` holds the new combination when the user chose
  // Save; false (keys empty) on Cancel, Esc, closing, or the safety timeout.
  using Done = std::function<void(bool saved, const std::vector<uint16_t>& keys)>;

  // Opens the window (non-modal; the caller's message loop drives it).
  bool open(const std::string& current, Done done);
  bool is_open() const { return window_ != nullptr; }

  // Feed from HotkeyListener's capture sink.
  void on_keys(const std::vector<uint16_t>& held, const std::vector<uint16_t>& peak,
               bool released);

  // Closes without saving.
  void cancel() { finish(false); }

 private:
  static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param);
  void finish(bool saved);
  void show(const std::string& combo, const std::string& status, bool problem);

  HWND window_ = nullptr;
  HWND combo_label_ = nullptr;
  HWND status_label_ = nullptr;
  HWND save_button_ = nullptr;
  HFONT text_font_ = nullptr;
  HFONT combo_font_ = nullptr;
  HBRUSH background_ = nullptr;
  bool status_is_problem_ = false;
  std::vector<uint16_t> chosen_;
  Done done_;
};

}  // namespace win32
}  // namespace pt

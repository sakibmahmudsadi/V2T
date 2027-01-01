#include "platform/win32/hotkey_dialog.h"

#include <algorithm>

#include "platform/win32/hotkey.h"

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kClassName[] = L"V2THotkeyDialog";
constexpr char kWaiting[] = "Waiting for keys...";
constexpr UINT_PTR kIdleTimer = 1;
// With the keyboard captured, a forgotten window would leave the keyboard
// dead; give up after a minute without a key press.
constexpr UINT kIdleTimeoutMs = 60 * 1000;
constexpr int kClientWidth = 440;
constexpr int kClientHeight = 236;

bool is_ctrl_alt_win(uint16_t code) {
  return code == VK_LCONTROL || code == VK_RCONTROL || code == VK_CONTROL ||
         code == VK_LMENU || code == VK_RMENU || code == VK_MENU || code == VK_LWIN ||
         code == VK_RWIN;
}

}  // namespace

std::string hotkey_problem(const std::vector<uint16_t>& keys) {
  if (keys.size() < 2) return "Press 2 or 3 keys together.";
  if (keys.size() > 3) return "That is more than 3 keys - use 2 or 3.";
  for (uint16_t key : keys) {
    if (key == VK_ESCAPE) return "Esc cancels a take, so it cannot be part of the hotkey.";
    if (key_name_from_code(key).empty()) {
      return key_display_name(key) + " cannot be used in a hotkey.";
    }
  }
  const bool all_modifiers = std::all_of(keys.begin(), keys.end(), key_is_modifier);
  const bool strong = std::any_of(keys.begin(), keys.end(), is_ctrl_alt_win);
  if (!all_modifiers && !strong) {
    return "Include Ctrl, Alt or Win - otherwise the keys would also type text.";
  }
  return std::string();
}

std::string describe_keys(const std::vector<uint16_t>& keys) {
  std::string text;
  for (size_t i = 0; i < keys.size(); ++i) {
    if (i != 0) text += " + ";
    text += key_display_name(keys[i]);
  }
  return text;
}

bool HotkeyDialog::open(const std::string& current, Done done) {
  if (window_ != nullptr) {
    SetForegroundWindow(window_);
    return true;
  }
  done_ = std::move(done);
  chosen_.clear();

  skin_.init();
  window_ = skin_.create_window(kClassName, L"V2T - Change hotkey", &HotkeyDialog::window_proc,
                                WS_EX_TOPMOST | WS_EX_DLGMODALFRAME, kClientWidth,
                                kClientHeight, this);
  if (window_ == nullptr) {
    skin_.release();
    return false;
  }

  skin_.add_label(window_, L"Press the keys you want to use, together (2 or 3 keys).",
                  {20, 12, 420, 32}, skin_.body(), ui::Ink::Text, false);
  skin_.add_well({0, 44, kClientWidth, 140});
  skin_.add_rule(44);
  skin_.add_rule(140);
  combo_label_ = skin_.add_label(window_, L"", {20, 79, 420, 107}, skin_.large(),
                                  ui::Ink::Text, true, SS_CENTER);
  status_label_ = skin_.add_label(window_, L"", {20, 150, 420, 184}, skin_.small_font(),
                                  ui::Ink::Muted, false);
  save_button_ = skin_.add_button(window_, L"Save", {236, 190, 324, 222}, IDOK, true);
  skin_.add_button(window_, L"Cancel", {332, 190, 420, 222}, IDCANCEL);

  show(kWaiting,
       "Now: " + current + ".  Enter saves, Esc cancels.", false);
  ShowWindow(window_, SW_SHOW);
  SetForegroundWindow(window_);
  SetTimer(window_, kIdleTimer, kIdleTimeoutMs, nullptr);
  return true;
}

void HotkeyDialog::show(const std::string& combo, const std::string& status, bool problem) {
  if (window_ == nullptr) return;
  ui::Skin::set_ink(combo_label_, combo == kWaiting ? ui::Ink::Muted : ui::Ink::Text);
  ui::Skin::set_ink(status_label_, problem ? ui::Ink::Danger : ui::Ink::Muted);
  SetWindowTextW(combo_label_, ui::widen(combo).c_str());
  SetWindowTextW(status_label_, ui::widen(status).c_str());
  EnableWindow(save_button_, chosen_.empty() ? FALSE : TRUE);
}

void HotkeyDialog::on_keys(const std::vector<uint16_t>& held, const std::vector<uint16_t>& peak,
                           bool released) {
  if (window_ == nullptr) return;
  SetTimer(window_, kIdleTimer, kIdleTimeoutMs, nullptr);  // any key resets the timeout

  if (!released) {
    chosen_.clear();
    show(describe_keys(held), "Let go of the keys to choose them.", false);
    return;
  }

  // A single Esc or Enter is a command to the window, not a hotkey.
  if (peak.size() == 1 && peak[0] == VK_ESCAPE) {
    finish(false);
    return;
  }
  if (peak.size() == 1 && peak[0] == VK_RETURN) {
    if (!chosen_.empty()) finish(true);
    return;
  }

  const std::string problem = hotkey_problem(peak);
  if (problem.empty()) {
    chosen_ = peak;
    show(describe_keys(peak), "Click Save (or press Enter) to use it.", false);
  } else {
    chosen_.clear();
    show(describe_keys(peak), problem, true);
  }
}

void HotkeyDialog::finish(bool saved) {
  if (window_ == nullptr) return;
  const std::vector<uint16_t> keys = saved ? chosen_ : std::vector<uint16_t>();
  KillTimer(window_, kIdleTimer);
  HWND window = window_;
  window_ = nullptr;
  DestroyWindow(window);
  skin_.release();
  Done done = std::move(done_);
  done_ = nullptr;
  if (done) done(saved && !keys.empty(), keys);
}

LRESULT CALLBACK HotkeyDialog::window_proc(HWND hwnd, UINT message, WPARAM w_param,
                                           LPARAM l_param) {
  if (message == WM_NCCREATE) {
    const auto* create = reinterpret_cast<const CREATESTRUCTW*>(l_param);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  }
  auto* self = reinterpret_cast<HotkeyDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self == nullptr || self->window_ != hwnd) {
    return DefWindowProcW(hwnd, message, w_param, l_param);
  }

  LRESULT result = 0;
  if (self->skin_.handle(hwnd, message, w_param, l_param, result)) return result;

  switch (message) {
    case WM_COMMAND:
      if (LOWORD(w_param) == IDOK) {
        self->finish(true);
      } else if (LOWORD(w_param) == IDCANCEL) {
        self->finish(false);
      }
      return 0;
    case WM_TIMER:
      if (w_param == kIdleTimer) self->finish(false);
      return 0;
    case WM_CLOSE:
      self->finish(false);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, w_param, l_param);
}

}  // namespace win32
}  // namespace pt

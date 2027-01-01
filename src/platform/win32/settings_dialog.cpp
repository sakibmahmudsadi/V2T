#include "platform/win32/settings_dialog.h"

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kClassName[] = L"V2TSettings";
constexpr int kClientWidth = 500;
constexpr int kClientHeight = 272;

constexpr int kHotkeyId = 201;
constexpr int kQuestionsId = 202;
constexpr int kFullStopId = 203;
constexpr int kWordsId = 204;

}  // namespace

bool SettingsDialog::open(const SettingsView& view, SettingsActions actions) {
  if (window_ != nullptr) {
    refresh(view);
    SetForegroundWindow(window_);
    return true;
  }
  actions_ = std::move(actions);

  skin_.init();
  window_ = skin_.create_window(kClassName, L"V2T - Settings", &SettingsDialog::window_proc,
                                WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kClientWidth,
                                kClientHeight, this);
  if (window_ == nullptr) {
    skin_.release();
    return false;
  }

  // A sheet of rows: the name at 20, the value at 124, the control up to 480.
  skin_.add_rule(0);
  skin_.add_label(window_, L"Hotkey", {20, 22, 116, 42}, skin_.body(), ui::Ink::Muted, false);
  hotkey_label_ = skin_.add_label(window_, L"", {124, 22, 384, 42}, skin_.body(),
                                  ui::Ink::Text, false, SS_LEFT | SS_ENDELLIPSIS);
  hotkey_button_ = skin_.add_button(window_, L"Change...", {392, 16, 480, 48}, kHotkeyId);

  skin_.add_rule(64);
  skin_.add_label(window_, L"Punctuation", {20, 80, 116, 100}, skin_.body(), ui::Ink::Muted,
                  false);
  questions_ = skin_.add_check(window_, L"Add ? to questions", {116, 74, 488, 106},
                                kQuestionsId);
  full_stop_ = skin_.add_check(window_, L"End other sentences with a full stop",
                                {116, 106, 488, 138}, kFullStopId);

  skin_.add_rule(148);
  skin_.add_label(window_, L"Word fixes", {20, 170, 116, 190}, skin_.body(), ui::Ink::Muted,
                  false);
  words_label_ = skin_.add_label(window_, L"", {124, 170, 384, 190}, skin_.body(),
                                 ui::Ink::Text, false);
  skin_.add_button(window_, L"Edit...", {392, 164, 480, 196}, kWordsId);

  skin_.add_rule(212);
  skin_.add_button(window_, L"Close", {392, 226, 480, 258}, IDCANCEL);

  refresh(view);
  ShowWindow(window_, SW_SHOW);
  SetForegroundWindow(window_);
  return true;
}

void SettingsDialog::refresh(const SettingsView& view) {
  if (window_ == nullptr) return;
  SetWindowTextW(hotkey_label_, ui::widen(view.hotkey).c_str());
  EnableWindow(hotkey_button_, view.idle ? TRUE : FALSE);
  SendMessageW(questions_, BM_SETCHECK, view.question_marks ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(full_stop_, BM_SETCHECK, view.full_stop ? BST_CHECKED : BST_UNCHECKED, 0);

  const std::wstring words =
      view.word_fixes == 0 ? L"None yet - for words V2T gets wrong"
      : view.word_fixes == 1 ? L"1 word"
                             : std::to_wstring(view.word_fixes) + L" words";
  SetWindowTextW(words_label_, words.c_str());
}

bool SettingsDialog::pre_translate(MSG* message) {
  if (window_ == nullptr || message->hwnd == nullptr) return false;
  if (message->hwnd != window_ && !IsChild(window_, message->hwnd)) return false;
  return IsDialogMessageW(window_, message) != FALSE;
}

void SettingsDialog::close() {
  if (window_ == nullptr) return;
  HWND window = window_;
  window_ = nullptr;
  DestroyWindow(window);
  skin_.release();
  if (actions_.closed) actions_.closed();
}

LRESULT CALLBACK SettingsDialog::window_proc(HWND hwnd, UINT message, WPARAM w_param,
                                             LPARAM l_param) {
  if (message == WM_NCCREATE) {
    const auto* create = reinterpret_cast<const CREATESTRUCTW*>(l_param);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  }
  auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self == nullptr || self->window_ != hwnd) {
    return DefWindowProcW(hwnd, message, w_param, l_param);
  }

  LRESULT result = 0;
  if (self->skin_.handle(hwnd, message, w_param, l_param, result)) return result;

  switch (message) {
    case DM_GETDEFID:
      return MAKELRESULT(IDCANCEL, DC_HASDEFID);  // Enter closes
    case WM_COMMAND: {
      // Copy: an action may close the window, which must not pull the
      // callbacks out from under the call.
      const SettingsActions actions = self->actions_;
      switch (LOWORD(w_param)) {
        case IDOK:
        case IDCANCEL:
          self->close();
          break;
        case kHotkeyId:
          if (actions.change_hotkey) actions.change_hotkey();
          break;
        case kWordsId:
          if (actions.word_fixes) actions.word_fixes();
          break;
        case kQuestionsId:
          if (actions.set_question_marks) {
            actions.set_question_marks(
                SendMessageW(self->questions_, BM_GETCHECK, 0, 0) == BST_CHECKED);
          }
          break;
        case kFullStopId:
          if (actions.set_full_stop) {
            actions.set_full_stop(SendMessageW(self->full_stop_, BM_GETCHECK, 0, 0) ==
                                  BST_CHECKED);
          }
          break;
        default:
          break;
      }
      return 0;
    }
    case WM_CLOSE:
      self->close();
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, w_param, l_param);
}

}  // namespace win32
}  // namespace pt

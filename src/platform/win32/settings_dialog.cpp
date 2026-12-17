#include "platform/win32/settings_dialog.h"

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kClassName[] = L"V2TSettings";
constexpr int kClientWidth = 460;
constexpr int kClientHeight = 352;

constexpr int kHotkeyId = 201;
constexpr int kQuestionsId = 202;
constexpr int kFullStopId = 203;
constexpr int kWordsId = 204;
constexpr int kAgainId = 205;

std::wstring widen(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed);
  return result;
}

HWND make_control(HWND parent, const wchar_t* type, const wchar_t* text, DWORD style, int x,
                  int y, int width, int height, int id, HFONT font) {
  HWND control = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, x, y, width,
                                 height, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return control;
}

}  // namespace

bool SettingsDialog::open(const SettingsView& view, SettingsActions actions) {
  if (window_ != nullptr) {
    refresh(view);
    SetForegroundWindow(window_);
    return true;
  }
  actions_ = std::move(actions);

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW window_class;
    ZeroMemory(&window_class, sizeof(window_class));
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &SettingsDialog::window_proc;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.hCursor = LoadCursor(nullptr, IDC_ARROW);
    window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    window_class.lpszClassName = kClassName;
    if (RegisterClassExW(&window_class) == 0) return false;
    registered = true;
  }

  const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
  const DWORD ex_style = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
  RECT frame{0, 0, kClientWidth, kClientHeight};
  AdjustWindowRectEx(&frame, style, FALSE, ex_style);
  const int width = frame.right - frame.left;
  const int height = frame.bottom - frame.top;
  RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

  window_ = CreateWindowExW(ex_style, kClassName, L"V2T - Settings", style,
                            work.left + (work.right - work.left - width) / 2,
                            work.top + (work.bottom - work.top - height) / 2, width, height,
                            nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (window_ == nullptr) return false;

  font_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                      L"Segoe UI");
  heading_font_ = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH, L"Segoe UI");
  background_ = CreateSolidBrush(GetSysColor(COLOR_WINDOW));

  // Hotkey
  make_control(window_, L"STATIC", L"Hotkey", SS_LEFT, 20, 16, 300, 20, 0, heading_font_);
  hotkey_label_ = make_control(window_, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 20, 40, 300,
                               24, 0, font_);
  hotkey_button_ = make_control(window_, L"BUTTON", L"Change...", WS_TABSTOP | BS_PUSHBUTTON,
                                330, 36, 110, 30, kHotkeyId, font_);

  // Punctuation
  make_control(window_, L"STATIC", L"Punctuation", SS_LEFT, 20, 84, 300, 20, 0, heading_font_);
  questions_ = make_control(window_, L"BUTTON", L"Add ? to questions",
                            WS_TABSTOP | BS_AUTOCHECKBOX, 20, 108, 420, 24, kQuestionsId, font_);
  full_stop_ = make_control(window_, L"BUTTON", L"End other sentences with a full stop",
                            WS_TABSTOP | BS_AUTOCHECKBOX, 20, 134, 420, 24, kFullStopId, font_);

  // Word fixes
  make_control(window_, L"STATIC", L"Word fixes", SS_LEFT, 20, 176, 300, 20, 0, heading_font_);
  words_label_ = make_control(window_, L"STATIC", L"", SS_LEFT, 20, 200, 300, 24, 0, font_);
  make_control(window_, L"BUTTON", L"Edit...", WS_TABSTOP | BS_PUSHBUTTON, 330, 196, 110, 30,
               kWordsId, font_);

  // Last text
  make_control(window_, L"STATIC", L"Last text", SS_LEFT, 20, 238, 300, 20, 0, heading_font_);
  last_label_ = make_control(window_, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, 20,
                             262, 300, 24, 0, font_);
  again_button_ = make_control(window_, L"BUTTON", L"Type again", WS_TABSTOP | BS_PUSHBUTTON, 330,
                               258, 110, 30, kAgainId, font_);

  make_control(window_, L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, 330, 308, 110, 30,
               IDCANCEL, font_);

  refresh(view);
  ShowWindow(window_, SW_SHOW);
  SetForegroundWindow(window_);
  return true;
}

void SettingsDialog::refresh(const SettingsView& view) {
  if (window_ == nullptr) return;
  SetWindowTextW(hotkey_label_, widen(view.hotkey).c_str());
  EnableWindow(hotkey_button_, view.idle ? TRUE : FALSE);
  SendMessageW(questions_, BM_SETCHECK, view.question_marks ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(full_stop_, BM_SETCHECK, view.full_stop ? BST_CHECKED : BST_UNCHECKED, 0);

  const std::wstring words =
      view.word_fixes == 0 ? L"None yet - for words V2T gets wrong"
      : view.word_fixes == 1 ? L"1 word"
                             : std::to_wstring(view.word_fixes) + L" words";
  SetWindowTextW(words_label_, words.c_str());

  const std::wstring last = view.last_text.empty()
                                ? std::wstring(L"Nothing typed yet")
                                : L"“" + widen(view.last_text) + L"”";
  SetWindowTextW(last_label_, last.c_str());
  EnableWindow(again_button_, view.idle && !view.last_text.empty() ? TRUE : FALSE);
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
  DeleteObject(font_);
  DeleteObject(heading_font_);
  DeleteObject(background_);
  font_ = heading_font_ = nullptr;
  background_ = nullptr;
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
        case kAgainId:
          if (actions.type_again) actions.type_again();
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
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC dc = reinterpret_cast<HDC>(w_param);
      SetBkColor(dc, GetSysColor(COLOR_WINDOW));
      SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
      return reinterpret_cast<LRESULT>(self->background_);
    }
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, w_param, l_param);
}

}  // namespace win32
}  // namespace pt

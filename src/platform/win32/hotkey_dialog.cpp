#include "platform/win32/hotkey_dialog.h"

#include <algorithm>

#include "platform/win32/hotkey.h"

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kClassName[] = L"V2THotkeyDialog";
constexpr UINT_PTR kIdleTimer = 1;
// With the keyboard captured, a forgotten window would leave the keyboard
// dead; give up after a minute without a key press.
constexpr UINT kIdleTimeoutMs = 60 * 1000;
constexpr int kClientWidth = 420;
constexpr int kClientHeight = 200;

std::wstring widen(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed);
  return result;
}

bool is_ctrl_alt_win(uint16_t code) {
  return code == VK_LCONTROL || code == VK_RCONTROL || code == VK_CONTROL ||
         code == VK_LMENU || code == VK_RMENU || code == VK_MENU || code == VK_LWIN ||
         code == VK_RWIN;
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

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW window_class;
    ZeroMemory(&window_class, sizeof(window_class));
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &HotkeyDialog::window_proc;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.hCursor = LoadCursor(nullptr, IDC_ARROW);
    window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    window_class.lpszClassName = kClassName;
    if (RegisterClassExW(&window_class) == 0) return false;
    registered = true;
  }

  const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
  const DWORD ex_style = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
  RECT frame{0, 0, kClientWidth, kClientHeight};
  AdjustWindowRectEx(&frame, style, FALSE, ex_style);
  const int width = frame.right - frame.left;
  const int height = frame.bottom - frame.top;
  RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

  window_ = CreateWindowExW(ex_style, kClassName, L"V2T - Change hotkey", style,
                            work.left + (work.right - work.left - width) / 2,
                            work.top + (work.bottom - work.top - height) / 2, width, height,
                            nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (window_ == nullptr) return false;

  text_font_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH, L"Segoe UI");
  combo_font_ = CreateFontW(-26, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, L"Segoe UI");
  background_ = CreateSolidBrush(GetSysColor(COLOR_WINDOW));

  make_control(window_, L"STATIC", L"Press the keys you want to use, together (2 or 3 keys).",
               SS_LEFT, 20, 16, 380, 22, 0, text_font_);
  combo_label_ = make_control(window_, L"STATIC", L"Waiting for keys...", SS_CENTER, 20, 50,
                              380, 40, 0, combo_font_);
  status_label_ = make_control(window_, L"STATIC", L"", SS_CENTER, 20, 100, 380, 40, 0,
                               text_font_);
  save_button_ = make_control(window_, L"BUTTON", L"Save", BS_DEFPUSHBUTTON | WS_DISABLED, 214,
                              152, 90, 30, IDOK, text_font_);
  make_control(window_, L"BUTTON", L"Cancel", BS_PUSHBUTTON, 312, 152, 90, 30, IDCANCEL,
               text_font_);

  show("Waiting for keys...",
       "Now: " + current + "    -    Enter saves, Esc cancels", false);
  ShowWindow(window_, SW_SHOW);
  SetForegroundWindow(window_);
  SetTimer(window_, kIdleTimer, kIdleTimeoutMs, nullptr);
  return true;
}

void HotkeyDialog::show(const std::string& combo, const std::string& status, bool problem) {
  if (window_ == nullptr) return;
  status_is_problem_ = problem;
  SetWindowTextW(combo_label_, widen(combo).c_str());
  SetWindowTextW(status_label_, widen(status).c_str());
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
  DeleteObject(text_font_);
  DeleteObject(combo_font_);
  DeleteObject(background_);
  text_font_ = combo_font_ = nullptr;
  background_ = nullptr;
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
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(w_param);
      SetBkColor(dc, GetSysColor(COLOR_WINDOW));
      const bool red = reinterpret_cast<HWND>(l_param) == self->status_label_ &&
                       self->status_is_problem_;
      SetTextColor(dc, red ? RGB(196, 43, 28) : GetSysColor(COLOR_WINDOWTEXT));
      return reinterpret_cast<LRESULT>(self->background_);
    }
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, w_param, l_param);
}

}  // namespace win32
}  // namespace pt

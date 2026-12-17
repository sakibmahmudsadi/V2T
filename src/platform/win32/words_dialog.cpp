#include "platform/win32/words_dialog.h"

#include <cctype>

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kClassName[] = L"V2TWordFixes";
constexpr int kClientWidth = 460;
constexpr int kClientHeight = 372;
constexpr int kListId = 101;
constexpr int kHeardId = 102;
constexpr int kTypedId = 103;
constexpr int kRemoveId = 104;
constexpr size_t kMaxHeard = 60;
constexpr size_t kMaxTyped = 120;

std::wstring widen(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed);
  return result;
}

std::string narrow(const std::wstring& value) {
  if (value.empty()) return std::string();
  const int needed = WideCharToMultiByte(CP_UTF8, 0, value.c_str(),
                                         static_cast<int>(value.size()), nullptr, 0, nullptr,
                                         nullptr);
  std::string result(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed, nullptr, nullptr);
  return result;
}

std::string window_text(HWND control) {
  const int length = GetWindowTextLengthW(control);
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  GetWindowTextW(control, &text[0], length + 1);
  text.resize(static_cast<size_t>(length));
  return narrow(text);
}

std::string trim(const std::string& value, const char* extra = "") {
  auto strip = [extra](char c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0 ||
           (c != '\0' && std::string(extra).find(c) != std::string::npos);
  };
  size_t begin = 0;
  size_t end = value.size();
  while (begin < end && strip(value[begin])) ++begin;
  while (end > begin && strip(value[end - 1])) --end;
  return value.substr(begin, end - begin);
}

bool same_word(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

HWND make_control(HWND parent, const wchar_t* type, const wchar_t* text, DWORD style,
                  DWORD ex_style, int x, int y, int width, int height, int id, HFONT font) {
  HWND control = CreateWindowExW(ex_style, type, text, WS_CHILD | WS_VISIBLE | style, x, y,
                                 width, height, parent,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return control;
}

}  // namespace

bool WordFixesDialog::open(const Fixes& current, Changed changed) {
  if (window_ != nullptr) {
    SetForegroundWindow(window_);
    return true;
  }
  fixes_ = current;
  changed_ = std::move(changed);

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW window_class;
    ZeroMemory(&window_class, sizeof(window_class));
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &WordFixesDialog::window_proc;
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

  window_ = CreateWindowExW(ex_style, kClassName, L"V2T - Word fixes", style,
                            work.left + (work.right - work.left - width) / 2,
                            work.top + (work.bottom - work.top - height) / 2, width, height,
                            nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (window_ == nullptr) return false;

  font_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                      L"Segoe UI");
  background_ = CreateSolidBrush(GetSysColor(COLOR_WINDOW));

  make_control(window_, L"STATIC",
               L"When V2T writes the word on the left, it types the one on the right.",
               SS_LEFT, 0, 20, 14, 420, 22, 0, font_);
  list_ = make_control(window_, L"LISTBOX", L"",
                       WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                       WS_EX_CLIENTEDGE, 20, 42, 420, 170, kListId, font_);
  make_control(window_, L"STATIC", L"V2T writes", SS_LEFT, 0, 20, 224, 200, 20, 0, font_);
  make_control(window_, L"STATIC", L"Type instead (empty = leave it out)", SS_LEFT, 0, 232, 224,
               208, 20, 0, font_);
  heard_ = make_control(window_, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE,
                        20, 246, 200, 28, kHeardId, font_);
  typed_ = make_control(window_, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE,
                        232, 246, 208, 28, kTypedId, font_);
  SendMessageW(heard_, EM_SETLIMITTEXT, kMaxHeard, 0);
  SendMessageW(typed_, EM_SETLIMITTEXT, kMaxTyped, 0);
  status_ = make_control(window_, L"STATIC", L"", SS_LEFT, 0, 20, 284, 420, 40, 0, font_);
  remove_button_ = make_control(window_, L"BUTTON", L"Remove", WS_TABSTOP | BS_PUSHBUTTON, 0, 20,
                                330, 100, 30, kRemoveId, font_);
  make_control(window_, L"BUTTON", L"Add", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 252, 330, 90, 30,
               IDOK, font_);
  make_control(window_, L"BUTTON", L"Close", WS_TABSTOP | BS_PUSHBUTTON, 0, 350, 330, 90, 30,
               IDCANCEL, font_);

  refill_list(-1);
  say("Example: Jimini -> Gemini. Enter adds, Esc closes.", false);
  ShowWindow(window_, SW_SHOW);
  SetForegroundWindow(window_);
  SetFocus(heard_);
  return true;
}

bool WordFixesDialog::pre_translate(MSG* message) {
  if (window_ == nullptr || message->hwnd == nullptr) return false;
  if (message->hwnd != window_ && !IsChild(window_, message->hwnd)) return false;
  return IsDialogMessageW(window_, message) != FALSE;
}

void WordFixesDialog::refill_list(int select) {
  SendMessageW(list_, LB_RESETCONTENT, 0, 0);
  for (const auto& fix : fixes_) {
    const std::string typed = fix.second.empty() ? "(left out)" : fix.second;
    const std::wstring line = widen(fix.first) + L"   →   " + widen(typed);
    SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
  }
  SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(select), 0);
  update_buttons();
}

void WordFixesDialog::update_buttons() {
  const LRESULT selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
  EnableWindow(remove_button_, selected != LB_ERR ? TRUE : FALSE);
}

void WordFixesDialog::say(const std::string& text, bool problem) {
  status_is_problem_ = problem;
  SetWindowTextW(status_, widen(text).c_str());
}

void WordFixesDialog::on_select() {
  const LRESULT selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
  if (selected != LB_ERR && static_cast<size_t>(selected) < fixes_.size()) {
    SetWindowTextW(heard_, widen(fixes_[static_cast<size_t>(selected)].first).c_str());
    SetWindowTextW(typed_, widen(fixes_[static_cast<size_t>(selected)].second).c_str());
    say("Change the right side and press Add to update it, or Remove it.", false);
  }
  update_buttons();
}

void WordFixesDialog::on_add() {
  // Dictating into these fields works too; drop the space and the end mark
  // V2T itself adds.
  const std::string heard = trim(window_text(heard_), ".,?!");
  const std::string typed = trim(window_text(typed_));
  if (heard.empty()) {
    say("Type the word V2T gets wrong on the left.", true);
    SetFocus(heard_);
    return;
  }
  bool has_letter = false;
  for (char c : heard) has_letter = has_letter || std::isalnum(static_cast<unsigned char>(c));
  if (!has_letter) {
    say("The word on the left needs at least one letter or digit.", true);
    SetFocus(heard_);
    return;
  }
  if (same_word(heard, typed)) {
    say("Both sides are the same word - nothing to fix.", true);
    return;
  }

  Fixes next = fixes_;
  int index = -1;
  for (size_t i = 0; i < next.size(); ++i) {
    if (same_word(next[i].first, heard)) index = static_cast<int>(i);
  }
  const bool update = index >= 0;
  if (update) {
    next[static_cast<size_t>(index)] = {heard, typed};
  } else {
    next.emplace_back(heard, typed);
    index = static_cast<int>(next.size()) - 1;
  }

  const std::string problem = changed_ ? changed_(next) : std::string();
  if (!problem.empty()) {
    say(problem, true);
    return;
  }
  fixes_ = next;
  refill_list(-1);
  SetWindowTextW(heard_, L"");
  SetWindowTextW(typed_, L"");
  SetFocus(heard_);
  say(std::string(update ? "Updated: " : "Added: ") + heard + " -> " +
          (typed.empty() ? "(left out)" : typed) + ". It works from the next take.",
      false);
}

void WordFixesDialog::on_remove() {
  const LRESULT selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
  if (selected == LB_ERR || static_cast<size_t>(selected) >= fixes_.size()) return;
  Fixes next = fixes_;
  const std::string heard = next[static_cast<size_t>(selected)].first;
  next.erase(next.begin() + selected);
  const std::string problem = changed_ ? changed_(next) : std::string();
  if (!problem.empty()) {
    say(problem, true);
    return;
  }
  fixes_ = next;
  refill_list(-1);
  SetWindowTextW(heard_, L"");
  SetWindowTextW(typed_, L"");
  say("Removed: " + heard + ".", false);
}

void WordFixesDialog::close() {
  if (window_ == nullptr) return;
  HWND window = window_;
  window_ = nullptr;
  DestroyWindow(window);
  DeleteObject(font_);
  DeleteObject(background_);
  font_ = nullptr;
  background_ = nullptr;
  changed_ = nullptr;
}

LRESULT CALLBACK WordFixesDialog::window_proc(HWND hwnd, UINT message, WPARAM w_param,
                                              LPARAM l_param) {
  if (message == WM_NCCREATE) {
    const auto* create = reinterpret_cast<const CREATESTRUCTW*>(l_param);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  }
  auto* self = reinterpret_cast<WordFixesDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self == nullptr || self->window_ != hwnd) {
    return DefWindowProcW(hwnd, message, w_param, l_param);
  }

  switch (message) {
    case DM_GETDEFID:
      return MAKELRESULT(IDOK, DC_HASDEFID);  // Enter = Add
    case WM_COMMAND:
      switch (LOWORD(w_param)) {
        case IDOK: self->on_add(); break;
        case IDCANCEL: self->close(); break;
        case kRemoveId: self->on_remove(); break;
        case kListId:
          if (HIWORD(w_param) == LBN_SELCHANGE) self->on_select();
          break;
        default: break;
      }
      return 0;
    case WM_CLOSE:
      self->close();
      return 0;
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(w_param);
      SetBkColor(dc, GetSysColor(COLOR_WINDOW));
      const bool red = reinterpret_cast<HWND>(l_param) == self->status_ && self->status_is_problem_;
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

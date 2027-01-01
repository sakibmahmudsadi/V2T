#include "platform/win32/words_dialog.h"

#include <algorithm>
#include <cctype>

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kClassName[] = L"V2TWordFixes";
constexpr int kClientWidth = 500;
constexpr int kClientHeight = 372;
constexpr RECT kListArea{12, 45, 488, 213};
constexpr RECT kScrollMark{490, 49, 494, 209};
constexpr int kRowHeight = 28;
constexpr int kListId = 101;
constexpr int kHeardId = 102;
constexpr int kTypedId = 103;
constexpr int kRemoveId = 104;
constexpr size_t kMaxHeard = 60;
constexpr size_t kMaxTyped = 120;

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

// The list has no scroll bar of its own (Windows draws that one light even in
// the dark theme): this adds wheel scrolling, and the window draws a slim mark.
LRESULT CALLBACK list_proc(HWND list, UINT message, WPARAM w_param, LPARAM l_param) {
  const auto original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(list, GWLP_USERDATA));
  const LRESULT before = CallWindowProcW(original, list, LB_GETTOPINDEX, 0, 0);
  LRESULT result = 0;
  if (message == WM_MOUSEWHEEL) {
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    static int turned = 0;  // touchpads send less than one notch at a time
    turned += GET_WHEEL_DELTA_WPARAM(w_param) * static_cast<int>(std::min(lines, 10u));
    const int rows = turned / WHEEL_DELTA;
    turned -= rows * WHEEL_DELTA;
    const LRESULT top = std::max<LRESULT>(0, before - rows);
    if (rows != 0) CallWindowProcW(original, list, LB_SETTOPINDEX, static_cast<WPARAM>(top), 0);
  } else {
    result = CallWindowProcW(original, list, message, w_param, l_param);
    if (message == WM_NCDESTROY) return result;
  }
  if (CallWindowProcW(original, list, LB_GETTOPINDEX, 0, 0) != before) {
    InvalidateRect(GetParent(list), nullptr, FALSE);
  }
  return result;
}

}  // namespace

bool WordFixesDialog::open(const Fixes& current, Changed changed) {
  if (window_ != nullptr) {
    SetForegroundWindow(window_);
    return true;
  }
  fixes_ = current;
  changed_ = std::move(changed);

  skin_.init();
  window_ = skin_.create_window(kClassName, L"V2T - Word fixes", &WordFixesDialog::window_proc,
                                WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kClientWidth,
                                kClientHeight, this);
  if (window_ == nullptr) {
    skin_.release();
    return false;
  }

  skin_.add_label(window_,
                  L"When V2T writes the word on the left, it types the one on the right.",
                  {20, 12, 480, 32}, skin_.body(), ui::Ink::Text, false);
  skin_.add_well({0, 44, kClientWidth, 214});
  skin_.add_rule(44);
  skin_.add_rule(213);
  const RECT list = skin_.px(kListArea);
  list_ = CreateWindowExW(0, L"LISTBOX", L"",
                          WS_CHILD | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                              LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
                          list.left, list.top, list.right - list.left, list.bottom - list.top,
                          window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kListId)),
                          GetModuleHandleW(nullptr), nullptr);
  SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(skin_.body()), FALSE);
  SendMessageW(list_, LB_SETITEMHEIGHT, 0, skin_.px(kRowHeight));
  SetWindowLongPtrW(list_, GWLP_USERDATA,
                    SetWindowLongPtrW(list_, GWLP_WNDPROC,
                                      reinterpret_cast<LONG_PTR>(&list_proc)));
  empty_ = skin_.add_label(window_, L"No word fixes yet", {30, 54, 480, 74}, skin_.body(),
                           ui::Ink::Muted, true);

  skin_.add_label(window_, L"V2T writes", {20, 224, 240, 242}, skin_.small_font(),
                  ui::Ink::Muted, false);
  skin_.add_label(window_, L"Type instead (empty = leave it out)", {260, 224, 480, 242},
                  skin_.small_font(), ui::Ink::Muted, false);
  heard_ = skin_.add_field(window_, {20, 244, 240, 276}, kHeardId);
  typed_ = skin_.add_field(window_, {260, 244, 480, 276}, kTypedId);
  SendMessageW(heard_, EM_SETLIMITTEXT, kMaxHeard, 0);
  SendMessageW(typed_, EM_SETLIMITTEXT, kMaxTyped, 0);
  status_ = skin_.add_label(window_, L"", {20, 284, 480, 318}, skin_.small_font(),
                            ui::Ink::Muted, false);
  remove_button_ =
      skin_.add_button(window_, L"Remove", {20, 326, 108, 358}, kRemoveId);
  skin_.add_button(window_, L"Add", {296, 326, 384, 358}, IDOK, true);
  skin_.add_button(window_, L"Close", {392, 326, 480, 358}, IDCANCEL);

  refill_list(-1);
  say("Example: Jimini → Gemini. Enter adds, Esc closes.", false);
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
    const std::wstring line = ui::widen(fix.first) + L"   →   " + ui::widen(typed);
    SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
  }
  SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(select), 0);
  ShowWindow(list_, fixes_.empty() ? SW_HIDE : SW_SHOWNA);
  ShowWindow(empty_, fixes_.empty() ? SW_SHOWNA : SW_HIDE);
  InvalidateRect(window_, nullptr, FALSE);  // the scroll mark
  update_buttons();
}

void WordFixesDialog::draw_row(const DRAWITEMSTRUCT& item) const {
  if (item.itemID >= fixes_.size()) return;  // (UINT)-1: an empty list
  const ui::Palette& c = skin_.colours();
  const auto& fix = fixes_[item.itemID];
  RECT row = item.rcItem;
  const HBRUSH back =
      CreateSolidBrush((item.itemState & ODS_SELECTED) != 0 ? c.selection : c.well);
  FillRect(item.hDC, &row, back);
  DeleteObject(back);

  const HGDIOBJ old = SelectObject(item.hDC, skin_.body());
  SetBkMode(item.hDC, TRANSPARENT);
  const auto cell = [&](const std::wstring& text, int left, int right, COLORREF colour) {
    RECT area{left, row.top, right, row.bottom};
    SetTextColor(item.hDC, colour);
    DrawTextW(item.hDC, text.c_str(), static_cast<int>(text.size()), &area,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  };
  // The columns stand over the text of the two fields below the list.
  cell(ui::widen(fix.first), skin_.px(18), skin_.px(222), c.text);
  cell(L"\u2192", skin_.px(230), skin_.px(250), c.muted);
  const bool left_out = fix.second.empty();
  cell(left_out ? L"(left out)" : ui::widen(fix.second), skin_.px(258), skin_.px(468),
       left_out ? c.muted : c.text);
  SelectObject(item.hDC, old);
}

void WordFixesDialog::draw_scroll_mark() const {
  const int count = static_cast<int>(fixes_.size());
  const RECT track = skin_.px(kScrollMark);
  const RECT list = skin_.px(kListArea);
  const int height = track.bottom - track.top;
  const int shown = (list.bottom - list.top) / skin_.px(kRowHeight);
  if (count <= shown) return;
  const int top = static_cast<int>(SendMessageW(list_, LB_GETTOPINDEX, 0, 0));
  const int length = std::max(skin_.px(16), height * shown / count);
  const int start = track.top + (height - length) * std::min(top, count - shown) /
                                    (count - shown);
  const ui::Palette& c = skin_.colours();
  const HDC dc = GetDC(window_);
  ui::round_rect(dc, RECT{track.left, start, track.right, start + length}, skin_.px(2), 0,
                 c.disabled, c.disabled, c.well);
  ReleaseDC(window_, dc);
}

void WordFixesDialog::update_buttons() {
  const LRESULT selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
  EnableWindow(remove_button_, selected != LB_ERR ? TRUE : FALSE);
}

void WordFixesDialog::say(const std::string& text, bool problem) {
  ui::Skin::set_ink(status_, problem ? ui::Ink::Danger : ui::Ink::Muted);
  SetWindowTextW(status_, ui::widen(text).c_str());
}

void WordFixesDialog::on_select() {
  const LRESULT selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
  if (selected != LB_ERR && static_cast<size_t>(selected) < fixes_.size()) {
    SetWindowTextW(heard_, ui::widen(fixes_[static_cast<size_t>(selected)].first).c_str());
    SetWindowTextW(typed_, ui::widen(fixes_[static_cast<size_t>(selected)].second).c_str());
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
  say(std::string(update ? "Updated: " : "Added: ") + heard + " → " +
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
  skin_.release();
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

  LRESULT result = 0;
  if (self->skin_.handle(hwnd, message, w_param, l_param, result)) {
    if (message == WM_PAINT) self->draw_scroll_mark();
    return result;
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
    case WM_DRAWITEM:
      self->draw_row(*reinterpret_cast<const DRAWITEMSTRUCT*>(l_param));
      return TRUE;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, w_param, l_param);
}

}  // namespace win32
}  // namespace pt

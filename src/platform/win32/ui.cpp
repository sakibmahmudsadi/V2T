#include "platform/win32/ui.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>

namespace pt {
namespace win32 {
namespace ui {
namespace {

constexpr wchar_t kControlProp[] = L"V2TUiControl";
// Label bits in GWLP_USERDATA (static controls do not use it themselves).
constexpr LONG_PTR kInkMask = 0x3;
constexpr LONG_PTR kOnWell = 0x4;

struct Control {
  WNDPROC original = nullptr;
  const Skin* skin = nullptr;
  bool check = false;  // a check box, not a push button
  bool hot = false;
};

COLORREF blend(COLORREF from, COLORREF to, float share) {
  const auto mix = [share](int a, int b) {
    return static_cast<int>(std::lround(a + (b - a) * share));
  };
  return RGB(mix(GetRValue(from), GetRValue(to)), mix(GetGValue(from), GetGValue(to)),
             mix(GetBValue(from), GetBValue(to)));
}

void fill(HDC dc, int left, int top, int right, int bottom, COLORREF colour) {
  if (right <= left || bottom <= top) return;
  // ETO_OPAQUE fills without creating a brush.
  const RECT area{left, top, right, bottom};
  const COLORREF old = SetBkColor(dc, colour);
  ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &area, nullptr, 0, nullptr);
  SetBkColor(dc, old);
}

std::wstring text_of(HWND window) {
  const int length = GetWindowTextLengthW(window);
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  GetWindowTextW(window, &text[0], length + 1);
  text.resize(static_cast<size_t>(length));
  return text;
}

void draw_text(HDC dc, const std::wstring& text, RECT area, HFONT font, COLORREF colour,
               UINT format) {
  const HGDIOBJ old = SelectObject(dc, font);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, colour);
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, format | DT_NOPREFIX);
  SelectObject(dc, old);
}

bool shows_focus(HWND window) {
  return GetFocus() == window &&
         (SendMessageW(window, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) == 0;
}

void draw_button(HDC dc, const RECT& area, HWND window, const Control& control) {
  const Skin& skin = *control.skin;
  const Palette& c = skin.colours();
  const bool enabled = IsWindowEnabled(window) != FALSE;
  const bool pressed = (SendMessageW(window, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
  const COLORREF face = enabled && pressed       ? c.control_pressed
                        : enabled && control.hot ? c.control_hot
                                                 : c.control;
  const bool focus = shows_focus(window);
  round_rect(dc, area, skin.px(4), skin.px(focus ? 2 : 1), face,
             focus ? c.text : c.control_border, c.window);
  draw_text(dc, text_of(window), area, skin.body(), enabled ? c.text : c.disabled,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

float distance_to_line(float x, float y, float x0, float y0, float x1, float y1) {
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float along =
      std::min(1.0f, std::max(0.0f, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)));
  return std::hypot(x - (x0 + along * dx), y - (y0 + along * dy));
}

// The tick of a check box of `size` pixels, with smooth edges.
void draw_tick(HDC dc, int left, int top, int size, COLORREF colour, COLORREF behind) {
  const float unit = static_cast<float>(size);
  const float half_stroke = unit * 0.05f;
  for (int y = size / 5; y < size * 4 / 5; ++y) {
    for (int x = size / 6; x < size * 5 / 6; ++x) {
      const float px = static_cast<float>(x) + 0.5f;
      const float py = static_cast<float>(y) + 0.5f;
      const float distance =
          std::min(distance_to_line(px, py, unit * 0.27f, unit * 0.52f, unit * 0.43f, unit * 0.68f),
                   distance_to_line(px, py, unit * 0.43f, unit * 0.68f, unit * 0.74f, unit * 0.35f));
      const float cover = std::min(1.0f, std::max(0.0f, half_stroke + 0.5f - distance));
      if (cover > 0.0f) SetPixelV(dc, left + x, top + y, blend(behind, colour, cover));
    }
  }
}

void draw_check(HDC dc, const RECT& area, HWND window, const Control& control) {
  const Skin& skin = *control.skin;
  const Palette& c = skin.colours();
  fill(dc, area.left, area.top, area.right, area.bottom, c.window);
  if (shows_focus(window)) {
    round_rect(dc, area, skin.px(4), skin.px(2), c.window, c.text, c.window);
  }
  const int size = skin.px(18);
  const int inset = skin.px(8);
  const int top = (area.top + area.bottom - size) / 2;
  const RECT box{area.left + inset, top, area.left + inset + size, top + size};
  const bool on = SendMessageW(window, BM_GETCHECK, 0, 0) == BST_CHECKED;
  const COLORREF face = on ? c.accent : control.hot ? c.control_hot : c.control;
  round_rect(dc, box, skin.px(3), skin.px(1), face, on ? c.accent : c.muted, c.window);
  if (on) draw_tick(dc, box.left, box.top, size, c.on_accent, c.accent);

  const RECT title{box.right + skin.px(10), area.top, area.right, area.bottom};
  draw_text(dc, text_of(window), title, skin.body(), c.text,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void paint_control(HWND window, const Control& control) {
  PAINTSTRUCT paint;
  const HDC dc = BeginPaint(window, &paint);
  if (dc == nullptr) return;
  RECT area;
  GetClientRect(window, &area);
  // Off-screen first, so hovering does not flicker. Freed right away.
  const HDC memory = CreateCompatibleDC(dc);
  const HBITMAP bitmap = CreateCompatibleBitmap(dc, area.right, area.bottom);
  const HGDIOBJ old = SelectObject(memory, bitmap);
  if (control.check) {
    draw_check(memory, area, window, control);
  } else {
    draw_button(memory, area, window, control);
  }
  BitBlt(dc, 0, 0, area.right, area.bottom, memory, 0, 0, SRCCOPY);
  SelectObject(memory, old);
  DeleteObject(bitmap);
  DeleteDC(memory);
  EndPaint(window, &paint);
}

LRESULT CALLBACK control_proc(HWND window, UINT message, WPARAM w_param, LPARAM l_param) {
  auto* control = static_cast<Control*>(GetPropW(window, kControlProp));
  if (control == nullptr) return DefWindowProcW(window, message, w_param, l_param);
  const WNDPROC original = control->original;

  switch (message) {
    case WM_PAINT:
      paint_control(window, *control);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_MOUSEMOVE:
      if (!control->hot) {
        control->hot = true;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        TrackMouseEvent(&track);
        InvalidateRect(window, nullptr, FALSE);
      }
      break;
    case WM_MOUSELEAVE:
      control->hot = false;
      InvalidateRect(window, nullptr, FALSE);
      break;
    // The standard controls draw these changes at once, in their own style and
    // without WM_PAINT. Redraw is switched off around them, then ours runs.
    case BM_SETSTATE:
    case BM_SETCHECK:
    case BM_SETSTYLE:
    case WM_SETTEXT:
    case WM_ENABLE:
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_UPDATEUISTATE: {
      const bool visible = (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE) != 0;
      if (visible) DefWindowProcW(window, WM_SETREDRAW, FALSE, 0);
      const LRESULT result = CallWindowProcW(original, window, message, w_param, l_param);
      if (visible) DefWindowProcW(window, WM_SETREDRAW, TRUE, 0);
      InvalidateRect(window, nullptr, FALSE);
      return result;
    }
    case WM_NCDESTROY:
      RemovePropW(window, kControlProp);
      SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original));
      delete control;
      return CallWindowProcW(original, window, message, w_param, l_param);
    default:
      break;
  }
  return CallWindowProcW(original, window, message, w_param, l_param);
}

void adopt(HWND window, Control* control) {
  if (window == nullptr || !SetPropW(window, kControlProp, control)) {
    delete control;
    return;
  }
  control->original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
      window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&control_proc)));
}

HFONT make_font(int height, int weight) {
  return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                     L"Segoe UI");
}

HWND make_child(HWND parent, const wchar_t* type, const wchar_t* text, DWORD style,
                const RECT& area, int id, HFONT font) {
  const HWND control = CreateWindowExW(
      0, type, text, WS_CHILD | WS_VISIBLE | style, area.left, area.top,
      area.right - area.left, area.bottom - area.top, parent,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
  SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return control;
}

bool apps_are_light() {
  DWORD value = 1;
  DWORD size = sizeof(value);
  RegGetValueW(HKEY_CURRENT_USER,
               L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
               L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
  return value != 0;
}

bool high_contrast() {
  HIGHCONTRASTW info;
  ZeroMemory(&info, sizeof(info));
  info.cbSize = sizeof(info);
  return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0) &&
         (info.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

}  // namespace

std::wstring widen(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed);
  return result;
}

void round_rect(HDC dc, const RECT& area, int radius, int border_width, COLORREF fill_colour,
                COLORREF border, COLORREF behind) {
  const int width = area.right - area.left;
  const int height = area.bottom - area.top;
  const int r = std::max(0, std::min(radius, std::min(width, height) / 2));
  const int b = border_width;

  // Everything but the corners is flat.
  fill(dc, area.left + r, area.top, area.right - r, area.bottom, border);
  fill(dc, area.left, area.top + r, area.right, area.bottom - r, border);
  fill(dc, area.left + r, area.top + b, area.right - r, area.bottom - b, fill_colour);
  fill(dc, area.left + b, area.top + r, area.right - b, area.bottom - r, fill_colour);

  // Each corner pixel is mixed by how much of it the two arcs cover.
  for (int y = 0; y < r; ++y) {
    for (int x = 0; x < r; ++x) {
      const float dx = static_cast<float>(r) - (static_cast<float>(x) + 0.5f);
      const float dy = static_cast<float>(r) - (static_cast<float>(y) + 0.5f);
      const float edge = std::sqrt(dx * dx + dy * dy) - static_cast<float>(r);
      const float outer = std::min(1.0f, std::max(0.0f, 0.5f - edge));
      const float inner = std::min(1.0f, std::max(0.0f, 0.5f - (edge + static_cast<float>(b))));
      const COLORREF colour = blend(behind, blend(border, fill_colour, inner), outer);
      const int right = area.right - 1 - x;
      const int bottom = area.bottom - 1 - y;
      SetPixelV(dc, area.left + x, area.top + y, colour);
      SetPixelV(dc, right, area.top + y, colour);
      SetPixelV(dc, area.left + x, bottom, colour);
      SetPixelV(dc, right, bottom, colour);
    }
  }
}

void use_themed_menus() {
  // Windows has no documented call for dark menus; these uxtheme exports are
  // what Explorer uses. They exist from Windows 10 1903 (build 18362) on.
  using GetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  using SetModeFn = int(WINAPI*)(int);
  using FlushFn = void(WINAPI*)();
  static const bool supported = [] {
    OSVERSIONINFOW version;
    ZeroMemory(&version, sizeof(version));
    version.dwOSVersionInfoSize = sizeof(version);
    const auto get_version = reinterpret_cast<GetVersionFn>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    return get_version != nullptr && get_version(&version) == 0 &&
           version.dwBuildNumber >= 18362;
  }();
  // Only if Windows loaded it already, which it does for any themed window.
  const HMODULE uxtheme = GetModuleHandleW(L"uxtheme.dll");
  if (!supported || uxtheme == nullptr) return;
  const auto set_mode = reinterpret_cast<SetModeFn>(
      reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135))));
  const auto flush = reinterpret_cast<FlushFn>(
      reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136))));
  if (set_mode == nullptr || flush == nullptr) return;
  set_mode(1);  // AllowDark: follow the Windows setting
  flush();
}

RECT Skin::px(const RECT& area) const {
  return RECT{px(area.left), px(area.top), px(area.right), px(area.bottom)};
}

void Skin::load_colours() {
  Palette& c = palette_;
  if (high_contrast()) {
    c.dark = false;
    c.window = c.well = c.field = GetSysColor(COLOR_WINDOW);
    c.text = c.muted = c.danger = GetSysColor(COLOR_WINDOWTEXT);
    c.rule = c.control_border = c.field_border = GetSysColor(COLOR_WINDOWTEXT);
    c.disabled = GetSysColor(COLOR_GRAYTEXT);
    c.control = c.control_hot = c.control_pressed = GetSysColor(COLOR_WINDOW);
    c.accent = GetSysColor(COLOR_HIGHLIGHT);
    c.on_accent = GetSysColor(COLOR_HIGHLIGHTTEXT);
    c.selection = GetSysColor(COLOR_WINDOW);
  } else if (apps_are_light()) {
    c.dark = false;
    c.window = RGB(249, 249, 249);
    c.well = RGB(255, 255, 255);
    c.rule = RGB(222, 222, 222);
    c.text = RGB(26, 26, 26);
    c.muted = RGB(94, 94, 94);
    c.disabled = RGB(160, 160, 160);
    c.danger = RGB(196, 43, 28);
    c.control = RGB(253, 253, 253);
    c.control_hot = RGB(242, 242, 242);
    c.control_pressed = RGB(232, 232, 232);
    c.control_border = RGB(200, 200, 200);
    c.accent = RGB(0, 103, 192);
    c.on_accent = RGB(255, 255, 255);
    c.field = RGB(255, 255, 255);
    c.field_border = RGB(134, 134, 134);
    c.selection = RGB(229, 229, 229);
  } else {
    c.dark = true;
    c.window = RGB(32, 32, 32);
    c.well = RGB(25, 25, 25);
    c.rule = RGB(54, 54, 54);
    c.text = RGB(242, 242, 242);
    c.muted = RGB(168, 168, 168);
    c.disabled = RGB(112, 112, 112);
    c.danger = RGB(255, 153, 164);
    c.control = RGB(48, 48, 48);
    c.control_hot = RGB(58, 58, 58);
    c.control_pressed = RGB(42, 42, 42);
    c.control_border = RGB(76, 76, 76);
    c.accent = RGB(59, 142, 222);
    c.on_accent = RGB(255, 255, 255);
    c.field = RGB(25, 25, 25);
    c.field_border = RGB(112, 112, 112);
    c.selection = RGB(58, 58, 58);
  }
  if (window_brush_ != nullptr) DeleteObject(window_brush_);
  if (well_brush_ != nullptr) DeleteObject(well_brush_);
  if (field_brush_ != nullptr) DeleteObject(field_brush_);
  window_brush_ = CreateSolidBrush(c.window);
  well_brush_ = CreateSolidBrush(c.well);
  field_brush_ = CreateSolidBrush(c.field);
}

void Skin::init() {
  const HDC screen = GetDC(nullptr);
  dpi_ = GetDeviceCaps(screen, LOGPIXELSY);
  ReleaseDC(nullptr, screen);
  load_colours();
  body_ = make_font(px(14), FW_NORMAL);
  small_ = make_font(px(12), FW_NORMAL);
  large_ = make_font(px(18), FW_SEMIBOLD);
}

void Skin::release() {
  for (HFONT* font : {&body_, &small_, &large_}) {
    if (*font != nullptr) DeleteObject(*font);
    *font = nullptr;
  }
  for (HBRUSH* brush : {&window_brush_, &well_brush_, &field_brush_}) {
    if (*brush != nullptr) DeleteObject(*brush);
    *brush = nullptr;
  }
  std::vector<RECT>().swap(wells_);
  std::vector<int>().swap(rules_);
  std::vector<Field>().swap(fields_);
}

void Skin::apply_title_bar(HWND window) const {
  // Windows 10 2004+ and 11; older versions return an error and keep theirs.
  const BOOL dark = palette_.dark ? TRUE : FALSE;
  DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
  const COLORREF caption = high_contrast() ? 0xFFFFFFFF /* default */ : palette_.window;
  DwmSetWindowAttribute(window, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
}

HWND Skin::create_window(const wchar_t* class_name, const wchar_t* title, WNDPROC proc,
                         DWORD ex_style, int width, int height, void* owner_data) {
  WNDCLASSEXW window_class;
  ZeroMemory(&window_class, sizeof(window_class));
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = proc;
  window_class.hInstance = GetModuleHandleW(nullptr);
  window_class.hCursor = LoadCursor(nullptr, IDC_ARROW);
  window_class.lpszClassName = class_name;
  if (RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    return nullptr;
  }

  const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  RECT frame{0, 0, px(width), px(height)};
  AdjustWindowRectEx(&frame, style, FALSE, ex_style);
  const int frame_width = frame.right - frame.left;
  const int frame_height = frame.bottom - frame.top;
  RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  const HWND window = CreateWindowExW(
      ex_style, class_name, title, style,
      work.left + (work.right - work.left - frame_width) / 2,
      work.top + (work.bottom - work.top - frame_height) / 2, frame_width, frame_height,
      nullptr, nullptr, GetModuleHandleW(nullptr), owner_data);
  if (window != nullptr) apply_title_bar(window);
  return window;
}

HWND Skin::add_label(HWND parent, const wchar_t* text, const RECT& area, HFONT font, Ink ink,
                     bool on_well, DWORD style) {
  const HWND label = make_child(parent, L"STATIC", text, style | SS_NOPREFIX, px(area), 0, font);
  SetWindowLongPtrW(label, GWLP_USERDATA,
                    static_cast<LONG_PTR>(ink) | (on_well ? kOnWell : 0));
  return label;
}

void Skin::set_ink(HWND label, Ink ink) {
  const LONG_PTR bits = GetWindowLongPtrW(label, GWLP_USERDATA);
  SetWindowLongPtrW(label, GWLP_USERDATA, (bits & ~kInkMask) | static_cast<LONG_PTR>(ink));
  InvalidateRect(label, nullptr, TRUE);
}

HWND Skin::add_button(HWND parent, const wchar_t* text, const RECT& area, int id,
                      bool is_default) {
  const HWND button =
      make_child(parent, L"BUTTON", text,
                 WS_TABSTOP | (is_default ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), px(area), id, body_);
  auto* control = new Control;
  control->skin = this;
  adopt(button, control);
  return button;
}

HWND Skin::add_check(HWND parent, const wchar_t* text, const RECT& area, int id) {
  const HWND button =
      make_child(parent, L"BUTTON", text, WS_TABSTOP | BS_AUTOCHECKBOX, px(area), id, body_);
  auto* control = new Control;
  control->skin = this;
  control->check = true;
  adopt(button, control);
  return button;
}

HWND Skin::add_field(HWND parent, const RECT& area, int id) {
  // The text sits in the middle of the frame that paint() draws.
  const RECT frame = px(area);
  const HDC dc = GetDC(parent);
  const HGDIOBJ old = SelectObject(dc, body_);
  TEXTMETRICW metrics;
  GetTextMetricsW(dc, &metrics);
  SelectObject(dc, old);
  ReleaseDC(parent, dc);
  const int line = metrics.tmHeight;
  const int top = frame.top + (frame.bottom - frame.top - line) / 2;
  const RECT inside{frame.left + px(10), top, frame.right - px(10), top + line};
  const HWND edit =
      make_child(parent, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, inside, id, body_);
  SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
  fields_.push_back(Field{area, edit});
  return edit;
}

void Skin::paint(HWND window) {
  PAINTSTRUCT paint;
  const HDC dc = BeginPaint(window, &paint);
  if (dc == nullptr) return;
  const Palette& c = palette_;
  fill(dc, paint.rcPaint.left, paint.rcPaint.top, paint.rcPaint.right, paint.rcPaint.bottom,
       c.window);
  for (const RECT& well : wells_) {
    const RECT area = px(well);
    fill(dc, area.left, area.top, area.right, area.bottom, c.well);
  }
  RECT client;
  GetClientRect(window, &client);
  for (const int y : rules_) fill(dc, 0, px(y), client.right, px(y) + px(1), c.rule);
  for (const Field& field : fields_) {
    const bool focused = GetFocus() == field.edit;
    round_rect(dc, px(field.area), px(4), px(focused ? 2 : 1), c.field,
               focused ? c.accent : c.field_border, c.window);
  }
  EndPaint(window, &paint);
}

bool Skin::handle(HWND window, UINT message, WPARAM w_param, LPARAM l_param, LRESULT& result) {
  result = 0;
  switch (message) {
    case WM_PAINT:
      paint(window);
      return true;
    case WM_ERASEBKGND:
      result = 1;
      return true;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      const HDC dc = reinterpret_cast<HDC>(w_param);
      const LONG_PTR bits =
          GetWindowLongPtrW(reinterpret_cast<HWND>(l_param), GWLP_USERDATA);
      const bool on_well = (bits & kOnWell) != 0;
      const Ink ink = static_cast<Ink>(bits & kInkMask);
      SetBkColor(dc, on_well ? palette_.well : palette_.window);
      SetTextColor(dc, ink == Ink::Danger  ? palette_.danger
                       : ink == Ink::Muted ? palette_.muted
                                           : palette_.text);
      result = reinterpret_cast<LRESULT>(on_well ? well_brush_ : window_brush_);
      return true;
    }
    case WM_CTLCOLOREDIT: {
      const HDC dc = reinterpret_cast<HDC>(w_param);
      SetBkColor(dc, palette_.field);
      SetTextColor(dc, palette_.text);
      result = reinterpret_cast<LRESULT>(field_brush_);
      return true;
    }
    case WM_CTLCOLORLISTBOX:
      result = reinterpret_cast<LRESULT>(well_brush_);
      return true;
    case WM_COMMAND:
      if (HIWORD(w_param) == EN_SETFOCUS || HIWORD(w_param) == EN_KILLFOCUS) {
        for (const Field& field : fields_) {
          if (reinterpret_cast<HWND>(l_param) != field.edit) continue;
          const RECT frame = px(field.area);
          InvalidateRect(window, &frame, FALSE);
        }
      }
      return false;  // the window still gets its command
    case WM_LBUTTONDOWN: {
      const POINT point{static_cast<short>(LOWORD(l_param)),
                        static_cast<short>(HIWORD(l_param))};
      for (const Field& field : fields_) {
        const RECT frame = px(field.area);
        if (PtInRect(&frame, point)) SetFocus(field.edit);
      }
      return false;
    }
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
      load_colours();
      apply_title_bar(window);
      RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
      return false;
    default:
      return false;
  }
}

}  // namespace ui
}  // namespace win32
}  // namespace pt

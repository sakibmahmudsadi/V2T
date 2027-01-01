// The look shared by V2T's windows, following the Windows light or dark theme:
// plain grey controls on one flat sheet divided by hairlines. The standard
// Windows blue marks a ticked box and the field being typed in, nothing else.
//
// Everything is plain GDI on the standard Windows controls. No UI framework,
// no GDI+ and no images, so an open window costs a few hundred KB and a closed
// one costs nothing. The controls stay real "Button", "Edit" and "ListBox"
// windows: keyboard use and screen readers keep working, only the painting is
// replaced.
//
// All positions are given for 100 % display scaling; Skin converts them.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace pt {
namespace win32 {
namespace ui {

std::wstring widen(const std::string& value);

struct Palette {
  bool dark = false;
  COLORREF window, well, rule;  // well: the recessed band behind lists and keys
  COLORREF text, muted, disabled, danger;
  COLORREF control, control_hot, control_pressed, control_border;
  COLORREF accent, on_accent;
  COLORREF field, field_border, selection;
};

enum class Ink { Text, Muted, Danger };

// Per-window state. init() when the window opens, release() when it closes.
class Skin {
 public:
  void init();
  void release();

  int px(int value) const { return MulDiv(value, dpi_, 96); }
  RECT px(const RECT& area) const;
  const Palette& colours() const { return palette_; }
  HFONT body() const { return body_; }
  HFONT small_font() const { return small_; }
  HFONT large() const { return large_; }

  // Creates a centred, captioned window with a client area of width x height.
  // `owner_data` reaches the window procedure through WM_NCCREATE.
  HWND create_window(const wchar_t* class_name, const wchar_t* title, WNDPROC proc,
                     DWORD ex_style, int width, int height, void* owner_data);

  // What paint() draws behind the controls.
  void add_well(const RECT& area) { wells_.push_back(area); }
  // A hairline across the whole window.
  void add_rule(int y) { rules_.push_back(y); }

  HWND add_label(HWND parent, const wchar_t* text, const RECT& area, HFONT font, Ink ink,
                 bool on_well, DWORD style = SS_LEFT);
  HWND add_button(HWND parent, const wchar_t* text, const RECT& area, int id,
                  bool is_default = false);
  HWND add_check(HWND parent, const wchar_t* text, const RECT& area, int id);
  // A single-line text field; its frame is drawn by paint().
  HWND add_field(HWND parent, const RECT& area, int id);

  static void set_ink(HWND label, Ink ink);

  void paint(HWND window);
  // Handles the messages every window treats the same way (painting, control
  // colours, clicks on a field's frame, a theme change). True when used.
  bool handle(HWND window, UINT message, WPARAM w_param, LPARAM l_param, LRESULT& result);

 private:
  struct Field {
    RECT area;
    HWND edit;
  };

  void load_colours();
  void apply_title_bar(HWND window) const;

  int dpi_ = 96;
  Palette palette_;
  HFONT body_ = nullptr;
  HFONT small_ = nullptr;
  HFONT large_ = nullptr;
  HBRUSH window_brush_ = nullptr;
  HBRUSH well_brush_ = nullptr;
  HBRUSH field_brush_ = nullptr;
  std::vector<RECT> wells_;
  std::vector<int> rules_;
  std::vector<Field> fields_;
};

// A filled rounded rectangle with a one-step border and smooth corners, drawn
// over a flat `behind` colour.
void round_rect(HDC dc, const RECT& area, int radius, int border_width, COLORREF fill,
                COLORREF border, COLORREF behind);

// Lets the tray menu follow the Windows dark theme. Harmless where Windows
// does not support it. Call before showing a menu.
void use_themed_menus();

}  // namespace ui
}  // namespace win32
}  // namespace pt

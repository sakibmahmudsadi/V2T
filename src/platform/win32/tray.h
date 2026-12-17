// The system tray icon.
//
// One icon that always shows what the app is doing, in the style of Handy's
// tray: a flat glyph, white on a dark taskbar and black on a light one, with a
// different glyph per state —
//
//   waiting    the V2T logo (cursor + waves) the app is up, waiting for the hotkey
//   recording  sound bars in a disc          listening; the bars follow your voice
//   working    three pulsing dots in a disc  the model is decoding
//   error      the microphone with a red "!" something went wrong (the tooltip says what)
//
// The artwork comes from core/tray_art (drawn from geometry at runtime), so the
// project ships no image files. Recording and working animate; the icon is
// only redrawn while they are showing, so an idle app does no drawing at all.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace pt {
namespace win32 {

// The message the shell sends to the owner window, and the command id of the
// "Quit" entry in the context menu.
constexpr UINT kTrayCallbackMessage = WM_APP + 40;
constexpr UINT kTrayCommandQuit = 1001;
constexpr UINT kTrayCommandHotkey = 1002;
constexpr UINT kTrayCommandWordFixes = 1003;
constexpr UINT kTrayCommandQuestionMarks = 1004;
constexpr UINT kTrayCommandFullStop = 1005;
constexpr UINT kTrayCommandTypeAgain = 1006;
constexpr UINT kTrayCommandSettings = 1007;

// What one attempt to show the icon next to the clock achieved.
enum class TrayPromotion {
  Pending,     // Explorer has not recorded the icon yet; try again later
  Promoted,    // done: the icon now sits on the taskbar, not in the overflow
  UserChoice,  // the user has already chosen (shown or hidden); left alone
  GaveUp,      // Explorer never recorded it, or the write failed; stop trying
};

enum class TrayState {
  Waiting,
  Recording,
  Working,
  Error,
};

// Writes one of the tray icons, composited over a taskbar-coloured
// background, to a 24-bit BMP (used to eyeball it without a screenshot).
bool render_tray_icon(const std::string& path, TrayState state, bool light_taskbar);

// True when Windows draws a light taskbar (Settings > Personalization >
// Colors > "Choose your default Windows mode" = Light).
bool taskbar_is_light();

class TrayIcon {
 public:
  ~TrayIcon();

  // Adds the icon to the notification area. `owner` is the window that
  // receives the context menu command.
  bool create(HWND owner, const std::string& tooltip, std::string& err);

  // Swaps the glyph and the tooltip. Does nothing when neither changed, so it
  // is cheap to call on every timer tick.
  void set_state(TrayState state, const std::string& tooltip);

  // Advances the animation one frame. `rms` is the latest microphone RMS
  // amplitude; the recording bars follow it. Call it from a timer (~10 Hz);
  // it does nothing unless the current glyph is animated.
  void animate(float rms);

  // Shows a Windows notification from the tray icon (a toast on Windows 10/11).
  // Local only: the text goes to the shell, nowhere else.
  void notify(const std::string& title, const std::string& text);

  // Re-reads the taskbar colour and redraws. Call on WM_SETTINGCHANGE.
  void refresh_theme();

  // Adds the icon again: after Explorer restarted (the "TaskbarCreated"
  // broadcast, a new taskbar knows nothing about the old one's icons), and
  // after promotion, so Explorer re-reads where to place it.
  void readd();

  // Moves the icon out of the "^" overflow onto the taskbar, beside the
  // language and network icons, once. Windows 11 keeps that choice per icon in
  // HKCU\Control Panel\NotifyIconSettings\<id>\IsPromoted, the value its own
  // Settings toggle writes. Explorer creates the <id> key a moment after the
  // icon is added, so call this on a timer until it stops returning Pending.
  // An existing IsPromoted value is the user's decision and is never
  // overwritten, so hiding the icon in Settings sticks.
  TrayPromotion promote_step();

  void destroy();

  TrayState state() const { return state_; }
  bool state_is_error() const { return state_ == TrayState::Error; }

 private:
  void redraw();

  HWND owner_ = nullptr;
  HICON icon_ = nullptr;
  NOTIFYICONDATAW data_{};
  bool created_ = false;
  bool light_taskbar_ = false;
  TrayState state_ = TrayState::Waiting;
  std::string tooltip_;
  float level_ = 0.0f;  // smoothed 0..1 voice level for the bars
  uint64_t clock_origin_ms_ = 0;
  int promote_attempts_ = 0;
};

}  // namespace win32
}  // namespace pt

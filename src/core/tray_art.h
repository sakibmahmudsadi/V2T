// The tray icon artwork, drawn from geometry at runtime.
//
// The style follows Handy's tray: a flat one-colour glyph that is white on a
// dark taskbar and black on a light one, with a different glyph per state —
//
//   waiting    the V2T logo: a text cursor with sound waves coming out of it
//   recording  a solid disc with sound bars cut out of it; the bars follow
//              your voice level, so a flat row of dots means "I hear nothing"
//   working    a solid disc with three dots cut out of it that pulse in turn
//   error      the microphone with a red "!" badge
//
// Portable on purpose: pure pixel math, no OS headers, so a Linux tray backend
// can reuse it as is. Shapes are signed distance functions, which gives
// anti-aliased edges at any icon size without supersampling.
#pragma once

#include <cstdint>
#include <vector>

namespace pt {

enum class TrayGlyph {
  Waiting,
  Recording,
  Working,
  Error,
};

struct TrayFrame {
  TrayGlyph glyph = TrayGlyph::Waiting;
  bool light_taskbar = false;  // true: draw the glyph black instead of white
  float level = 0.0f;          // 0..1, the voice level (recording only)
  double seconds = 0.0;        // animation clock (recording and working)
};

// Renders one frame as size x size pixels, 4 bytes each in B, G, R, A order
// with straight (not premultiplied) alpha — the layout Windows icons use.
std::vector<uint8_t> render_tray_art(const TrayFrame& frame, int size);

// True for the glyphs that move, i.e. the ones worth redrawing on a timer.
bool tray_glyph_is_animated(TrayGlyph glyph);

// Maps a chunk's RMS amplitude to the 0..1 level the bars show. Logarithmic,
// because loudness is: -48 dBFS (room noise) is 0, -18 dBFS (close speech) is 1.
float tray_level_from_rms(float rms);

}  // namespace pt

#include "core/tray_art.h"

#include <algorithm>
#include <cmath>

namespace pt {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct Vec {
  double x;
  double y;
};

// --- Signed distances, in icon units (the icon is the unit square). ---------
// Negative inside, positive outside. Union is min, cut-out is max(a, -b).

double circle(Vec p, Vec c, double r) {
  return std::hypot(p.x - c.x, p.y - c.y) - r;
}

// A line segment with round ends, thickened by r.
double capsule(Vec p, Vec a, Vec b, double r) {
  const double bx = b.x - a.x, by = b.y - a.y;
  const double px = p.x - a.x, py = p.y - a.y;
  const double len2 = bx * bx + by * by;
  const double t = len2 > 0.0 ? std::clamp((px * bx + py * by) / len2, 0.0, 1.0) : 0.0;
  return std::hypot(px - bx * t, py - by * t) - r;
}

// The lower half of a ring (the microphone's holder), with round ends.
double lower_arc(Vec p, Vec c, double radius, double half_width) {
  if (p.y >= c.y) return std::fabs(circle(p, c, radius)) - half_width;
  const double left = std::hypot(p.x - (c.x - radius), p.y - c.y);
  const double right = std::hypot(p.x - (c.x + radius), p.y - c.y);
  return std::min(left, right) - half_width;
}

// An arc on the right of c, spanning +-angle around the x axis, round ends.
double right_arc(Vec p, Vec c, double radius, double angle, double half_width) {
  if (std::fabs(std::atan2(p.y - c.y, p.x - c.x)) <= angle) {
    return std::fabs(circle(p, c, radius)) - half_width;
  }
  const double ex = c.x + radius * std::cos(angle);
  const double ey = radius * std::sin(angle);
  return std::min(std::hypot(p.x - ex, p.y - (c.y + ey)), std::hypot(p.x - ex, p.y - (c.y - ey))) -
         half_width;
}

// --- The glyphs. --------------------------------------------------------------

constexpr double kStroke = 0.095;  // 3 px at 32 px, still 1.5 px at 16 px

// An outlined microphone: capsule head, U-shaped holder, stem, base.
double microphone(Vec p) {
  const double half = kStroke / 2.0;
  const double head = std::fabs(capsule(p, {0.5, 0.24}, {0.5, 0.42}, 0.13)) - half;
  const double holder = lower_arc(p, {0.5, 0.42}, 0.25, half);
  const double stem = capsule(p, {0.5, 0.67}, {0.5, 0.86}, half);
  const double base = capsule(p, {0.35, 0.86}, {0.65, 0.86}, half);
  return std::min(std::min(head, holder), std::min(stem, base));
}

// The V2T logo: a text cursor (I-beam) with two sound waves coming out of it —
// your voice, typed where the cursor is.
double logo(Vec p) {
  const double half = kStroke / 2.0;
  double d = capsule(p, {0.3, 0.2}, {0.3, 0.8}, half);           // the stem
  d = std::min(d, capsule(p, {0.18, 0.17}, {0.42, 0.17}, half));  // top serif
  d = std::min(d, capsule(p, {0.18, 0.83}, {0.42, 0.83}, half));  // bottom serif
  d = std::min(d, right_arc(p, {0.3, 0.5}, 0.27, 0.8, half));     // inner wave
  d = std::min(d, right_arc(p, {0.3, 0.5}, 0.47, 0.8, half));     // outer wave
  return d;
}

constexpr Vec kCentre{0.5, 0.5};
constexpr double kDisc = 0.46;

// Five sound bars cut out of a disc. Their height follows the voice level,
// shaped like a speech envelope (tallest in the middle) and wobbling a little
// so the icon visibly breathes while you talk.
double recording(Vec p, float level, double seconds) {
  static const double kEnvelope[5] = {0.55, 0.8, 1.0, 0.8, 0.55};
  const double bar_radius = 0.0425;
  const double max_half_height = 0.2;
  double bars = 1e9;
  for (int i = 0; i < 5; ++i) {
    const double wobble = 0.7 + 0.3 * std::sin(seconds * 2.0 * kPi * 1.3 + i * 1.1);
    const double h = max_half_height * std::clamp(level * kEnvelope[i] * wobble, 0.0, 1.0);
    const double x = 0.5 + (i - 2) * 0.15;
    bars = std::min(bars, capsule(p, {x, 0.5 - h}, {x, 0.5 + h}, bar_radius));
  }
  return std::max(circle(p, kCentre, kDisc), -bars);
}

// Three dots cut out of a disc, swelling one after the other: "thinking".
double working(Vec p, double seconds) {
  const double phase = std::fmod(seconds * 1.2, 1.0);
  double dots = 1e9;
  for (int k = 0; k < 3; ++k) {
    const double pulse = std::pow(0.5 + 0.5 * std::cos(2.0 * kPi * (phase - k / 3.0)), 3.0);
    const double r = 0.055 + 0.035 * pulse;
    dots = std::min(dots, circle(p, {0.5 + (k - 1) * 0.2, 0.5}, r));
  }
  return std::max(circle(p, kCentre, kDisc), -dots);
}

constexpr Vec kBadge{0.76, 0.76};
constexpr double kBadgeRadius = 0.2;
constexpr double kBadgeGap = 0.045;  // keeps the badge from merging into the mic

// The error state's microphone: shrunk and nudged up-left so the badge only
// clips the end of the base, instead of cutting the holder into a stray stub.
double small_microphone(Vec p) {
  const double scale = 0.85;
  const Vec q{(p.x - 0.43) / scale + 0.5, (p.y - 0.48) / scale + 0.5};
  return microphone(q) * scale;
}

// --- Compositing. -------------------------------------------------------------

struct Rgb {
  double r, g, b;
};

// A premultiplied RGBA pixel, painted with the "over" operator.
struct Pixel {
  double r = 0, g = 0, b = 0, a = 0;
  void paint(const Rgb& colour, double coverage) {
    r = colour.r * coverage + r * (1.0 - coverage);
    g = colour.g * coverage + g * (1.0 - coverage);
    b = colour.b * coverage + b * (1.0 - coverage);
    a = coverage + a * (1.0 - coverage);
  }
};

// Distance in icon units -> pixel coverage: a one-pixel-wide linear ramp
// across the edge is all the anti-aliasing a 16-32 px icon needs.
double coverage(double distance, int size) {
  return std::clamp(0.5 - distance * size, 0.0, 1.0);
}

uint8_t to_byte(double value) {
  return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
}

}  // namespace

std::vector<uint8_t> render_tray_art(const TrayFrame& frame, int size) {
  std::vector<uint8_t> bgra(static_cast<size_t>(size) * size * 4, 0);
  if (size <= 0) return bgra;

  // Handy's convention: white glyph on a dark taskbar, black on a light one.
  const Rgb ink = frame.light_taskbar ? Rgb{0.06, 0.06, 0.06} : Rgb{1.0, 1.0, 1.0};
  const Rgb alert{0.92, 0.27, 0.25};
  const Rgb white{1.0, 1.0, 1.0};

  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const Vec p{(x + 0.5) / size, (y + 0.5) / size};
      Pixel pixel;
      switch (frame.glyph) {
        case TrayGlyph::Waiting:
          pixel.paint(ink, coverage(logo(p), size));
          break;
        case TrayGlyph::Recording:
          pixel.paint(ink, coverage(recording(p, frame.level, frame.seconds), size));
          break;
        case TrayGlyph::Working:
          pixel.paint(ink, coverage(working(p, frame.seconds), size));
          break;
        case TrayGlyph::Error: {
          const double clear = circle(p, kBadge, kBadgeRadius + kBadgeGap);
          pixel.paint(ink, coverage(std::max(small_microphone(p), -clear), size));
          pixel.paint(alert, coverage(circle(p, kBadge, kBadgeRadius), size));
          const double bang =
              std::min(capsule(p, {kBadge.x, 0.66}, {kBadge.x, 0.77}, 0.032),
                       circle(p, {kBadge.x, 0.855}, 0.034));
          pixel.paint(white, coverage(bang, size));
          break;
        }
      }

      const size_t i = (static_cast<size_t>(y) * size + x) * 4;
      if (pixel.a > 0.0) {
        bgra[i + 0] = to_byte(pixel.b / pixel.a);
        bgra[i + 1] = to_byte(pixel.g / pixel.a);
        bgra[i + 2] = to_byte(pixel.r / pixel.a);
        bgra[i + 3] = to_byte(pixel.a);
      }
    }
  }
  return bgra;
}

bool tray_glyph_is_animated(TrayGlyph glyph) {
  return glyph == TrayGlyph::Recording || glyph == TrayGlyph::Working;
}

float tray_level_from_rms(float rms) {
  if (rms <= 0.0f) return 0.0f;
  const float db = 20.0f * std::log10(rms);
  return std::clamp((db + 48.0f) / 30.0f, 0.0f, 1.0f);
}

}  // namespace pt

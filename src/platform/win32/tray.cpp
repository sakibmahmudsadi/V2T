#include "platform/win32/tray.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "core/tray_art.h"

namespace pt {
namespace win32 {
namespace {

// The shell scales it to the notification area's size (16 px at 100 %, 24 at
// 150 %, ...); the artwork is anti-aliased, so the scaling stays clean.
constexpr int kIconSize = 32;

std::wstring widen(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), &result[0],
                      needed);
  return result;
}

TrayGlyph glyph_for(TrayState state) {
  switch (state) {
    case TrayState::Waiting: return TrayGlyph::Waiting;
    case TrayState::Recording: return TrayGlyph::Recording;
    case TrayState::Working: return TrayGlyph::Working;
    case TrayState::Error: return TrayGlyph::Error;
  }
  return TrayGlyph::Waiting;
}

BITMAPINFO top_down_info(int bits_per_pixel) {
  BITMAPINFO info;
  ZeroMemory(&info, sizeof(info));
  info.bmiHeader.biSize = sizeof(info.bmiHeader);
  info.bmiHeader.biWidth = kIconSize;
  info.bmiHeader.biHeight = -kIconSize;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = static_cast<WORD>(bits_per_pixel);
  info.bmiHeader.biCompression = BI_RGB;
  return info;
}

// Builds a shell icon from straight-alpha BGRA pixels. The 32-bit colour
// bitmap carries the alpha; the 1-bit mask is all zeros because the shell
// uses the alpha channel whenever it is present.
HICON make_icon(const std::vector<uint8_t>& bgra) {
  HDC screen = GetDC(nullptr);

  BITMAPINFO colour_info = top_down_info(32);
  void* colour_bits = nullptr;
  HBITMAP colour = CreateDIBSection(screen, &colour_info, DIB_RGB_COLORS, &colour_bits,
                                    nullptr, 0);
  BITMAPINFO mask_info = top_down_info(1);
  void* mask_bits = nullptr;
  HBITMAP mask = CreateDIBSection(screen, &mask_info, DIB_RGB_COLORS, &mask_bits, nullptr, 0);
  ReleaseDC(nullptr, screen);

  HICON icon = nullptr;
  if (colour != nullptr && colour_bits != nullptr && mask != nullptr && mask_bits != nullptr) {
    std::memcpy(colour_bits, bgra.data(), bgra.size());
    const int mask_stride = ((kIconSize + 31) / 32) * 4;
    std::memset(mask_bits, 0, static_cast<size_t>(mask_stride) * kIconSize);

    ICONINFO info;
    ZeroMemory(&info, sizeof(info));
    info.fIcon = TRUE;
    info.hbmMask = mask;
    info.hbmColor = colour;
    icon = CreateIconIndirect(&info);  // copies the bitmaps
  }
  if (mask != nullptr) DeleteObject(mask);
  if (colour != nullptr) DeleteObject(colour);
  return icon;
}

// Explorer stores paths under known folders as "{folder GUID}\rest" (e.g.
// Program Files); expand those so they compare with a real path.
std::wstring expand_known_folder(const std::wstring& stored) {
  if (stored.empty() || stored[0] != L'{') return stored;
  const size_t close = stored.find(L'}');
  if (close == std::wstring::npos) return stored;
  CLSID folder;
  if (FAILED(CLSIDFromString(stored.substr(0, close + 1).c_str(), &folder))) return stored;
  PWSTR base = nullptr;
  if (FAILED(SHGetKnownFolderPath(folder, 0, nullptr, &base))) return stored;
  std::wstring expanded = std::wstring(base) + stored.substr(close + 1);
  CoTaskMemFree(base);
  return expanded;
}

std::wstring module_path() {
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n == 0) return std::wstring();
    if (n < buffer.size()) return std::wstring(buffer.data(), n);
    buffer.resize(buffer.size() * 2);
  }
}

}  // namespace

bool taskbar_is_light() {
  DWORD value = 0;
  DWORD size = sizeof(value);
  const LSTATUS status = RegGetValueW(
      HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
      L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
  // Missing value: Windows 10 before 1903, whose taskbar is always dark.
  return status == ERROR_SUCCESS && value != 0;
}

bool render_tray_icon(const std::string& path, TrayState state, bool light_taskbar) {
  TrayFrame frame;
  frame.glyph = glyph_for(state);
  frame.light_taskbar = light_taskbar;
  frame.level = 0.8f;      // a representative still: bars up, dots mid-pulse
  frame.seconds = 0.3;
  const std::vector<uint8_t> pixels = render_tray_art(frame, kIconSize);

  // The taskbar colours of Windows 11's dark and light modes.
  const int background = light_taskbar ? 243 : 32;

  BITMAPINFO info = top_down_info(24);
  const size_t stride = ((kIconSize * 3 + 3) / 4) * 4;
  std::vector<uint8_t> bmp(stride * static_cast<size_t>(kIconSize), 0);
  for (int y = 0; y < kIconSize; ++y) {
    for (int x = 0; x < kIconSize; ++x) {
      const size_t source = (static_cast<size_t>(y) * kIconSize + x) * 4;
      const size_t target = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 3;
      const int alpha = pixels[source + 3];
      for (int c = 0; c < 3; ++c) {
        bmp[target + c] = static_cast<uint8_t>(
            (pixels[source + c] * alpha + background * (255 - alpha) + 127) / 255);
      }
    }
  }

  BITMAPFILEHEADER header;
  ZeroMemory(&header, sizeof(header));
  header.bfType = 0x4D42;
  header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
  header.bfSize = static_cast<DWORD>(header.bfOffBits + bmp.size());

  HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  bool ok = false;
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    ok = WriteFile(file, &header, sizeof(header), &written, nullptr) &&
         WriteFile(file, &info.bmiHeader, sizeof(info.bmiHeader), &written, nullptr) &&
         WriteFile(file, bmp.data(), static_cast<DWORD>(bmp.size()), &written, nullptr);
    CloseHandle(file);
  }
  return ok;
}

TrayIcon::~TrayIcon() {
  destroy();
}

bool TrayIcon::create(HWND owner, const std::string& tooltip, std::string& err) {
  owner_ = owner;
  light_taskbar_ = taskbar_is_light();
  clock_origin_ms_ = GetTickCount64();
  state_ = TrayState::Waiting;
  tooltip_ = tooltip;

  TrayFrame frame;
  frame.light_taskbar = light_taskbar_;
  icon_ = make_icon(render_tray_art(frame, kIconSize));
  if (icon_ == nullptr) {
    err = "cannot build the tray icon";
    return false;
  }

  ZeroMemory(&data_, sizeof(data_));
  data_.cbSize = sizeof(NOTIFYICONDATAW);
  data_.hWnd = owner;
  data_.uID = 1;
  data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  data_.uCallbackMessage = kTrayCallbackMessage;
  data_.hIcon = icon_;
  wcsncpy(data_.szTip, widen(tooltip).c_str(), 63);

  if (!Shell_NotifyIconW(NIM_ADD, &data_)) {
    err = "cannot add the tray icon (Windows error " + std::to_string(GetLastError()) + ")";
    return false;
  }
  created_ = true;

  // Ask for the modern behaviour: the icon lands in the overflow area of the
  // notification area until the user pins it.
  NOTIFYICONDATAW version = data_;
  version.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &version);
  return true;
}

void TrayIcon::set_state(TrayState state, const std::string& tooltip) {
  // The controller re-asserts the state on every timer tick in some paths;
  // rebuilding an identical icon 10 times a second would be pure waste.
  if (state == state_ && tooltip == tooltip_) return;
  if (state != state_) {
    // Each animation starts from its first frame, with the bars down.
    clock_origin_ms_ = GetTickCount64();
    level_ = 0.0f;
  }
  state_ = state;
  tooltip_ = tooltip;
  wcsncpy(data_.szTip, widen(tooltip).c_str(), 63);
  redraw();
}

void TrayIcon::animate(float rms) {
  if (!tray_glyph_is_animated(glyph_for(state_))) return;
  // Rise fast, fall slowly: the bars jump with a syllable and settle back,
  // which reads as "listening" rather than as flicker.
  const float target = tray_level_from_rms(rms);
  level_ += (target - level_) * (target > level_ ? 0.6f : 0.25f);
  redraw();
}

void TrayIcon::refresh_theme() {
  const bool light = taskbar_is_light();
  if (light == light_taskbar_) return;
  light_taskbar_ = light;
  redraw();
}

void TrayIcon::readd() {
  if (!created_) return;
  // Harmless when the icon is already gone (Explorer restarted); when it is
  // still there, removing it first makes Explorer place it afresh, reading
  // IsPromoted again.
  Shell_NotifyIconW(NIM_DELETE, &data_);
  Shell_NotifyIconW(NIM_ADD, &data_);
  NOTIFYICONDATAW version = data_;
  version.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &version);
}

TrayPromotion TrayIcon::promote_step() {
  if (!created_) return TrayPromotion::Pending;
  // ~10 s of 100 ms ticks; Explorer records a new icon well within that.
  if (++promote_attempts_ > 100) return TrayPromotion::GaveUp;

  const std::wstring self = module_path();
  HKEY root = nullptr;
  if (self.empty() ||
      RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0,
                    KEY_ENUMERATE_SUB_KEYS, &root) != ERROR_SUCCESS) {
    return TrayPromotion::Pending;
  }

  TrayPromotion result = TrayPromotion::Pending;
  wchar_t name[256];
  for (DWORD index = 0; result == TrayPromotion::Pending; ++index) {
    DWORD name_length = 256;
    if (RegEnumKeyExW(root, index, name, &name_length, nullptr, nullptr, nullptr, nullptr) !=
        ERROR_SUCCESS) {
      break;
    }
    HKEY entry = nullptr;
    if (RegOpenKeyExW(root, name, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &entry) != ERROR_SUCCESS) {
      continue;
    }

    wchar_t path[1024] = {0};
    DWORD path_size = sizeof(path) - sizeof(wchar_t);
    DWORD uid = 0;
    DWORD uid_size = sizeof(uid);
    const bool ours =
        RegGetValueW(entry, nullptr, L"ExecutablePath", RRF_RT_REG_SZ, nullptr, path,
                     &path_size) == ERROR_SUCCESS &&
        RegGetValueW(entry, nullptr, L"UID", RRF_RT_REG_DWORD, nullptr, &uid, &uid_size) ==
            ERROR_SUCCESS &&
        uid == data_.uID && _wcsicmp(expand_known_folder(path).c_str(), self.c_str()) == 0;
    if (ours) {
      DWORD promoted = 0;
      DWORD promoted_size = sizeof(promoted);
      if (RegGetValueW(entry, nullptr, L"IsPromoted", RRF_RT_REG_DWORD, nullptr, &promoted,
                       &promoted_size) == ERROR_SUCCESS) {
        result = TrayPromotion::UserChoice;
      } else {
        const DWORD one = 1;
        result = RegSetValueExW(entry, L"IsPromoted", 0, REG_DWORD,
                                reinterpret_cast<const BYTE*>(&one), sizeof(one)) == ERROR_SUCCESS
                     ? TrayPromotion::Promoted
                     : TrayPromotion::GaveUp;
      }
    }
    RegCloseKey(entry);
  }
  RegCloseKey(root);
  return result;
}

void TrayIcon::redraw() {
  if (!created_) return;
  TrayFrame frame;
  frame.glyph = glyph_for(state_);
  frame.light_taskbar = light_taskbar_;
  frame.level = level_;
  frame.seconds = static_cast<double>(GetTickCount64() - clock_origin_ms_) / 1000.0;

  HICON next = make_icon(render_tray_art(frame, kIconSize));
  if (next == nullptr) return;  // keep showing the previous frame
  data_.hIcon = next;
  Shell_NotifyIconW(NIM_MODIFY, &data_);
  // The shell has its own copy now; the old handle can go.
  if (icon_ != nullptr) DestroyIcon(icon_);
  icon_ = next;
}

void TrayIcon::notify(const std::string& title, const std::string& text) {
  if (!created_) return;
  // A copy: NIF_INFO left in data_ would show the notification again on
  // every animation frame.
  NOTIFYICONDATAW note = data_;
  note.uFlags = NIF_INFO;
  note.dwInfoFlags = NIIF_INFO;
  wcsncpy(note.szInfoTitle, widen(title).c_str(), 63);
  note.szInfoTitle[63] = L'\0';
  wcsncpy(note.szInfo, widen(text).c_str(), 255);
  note.szInfo[255] = L'\0';
  Shell_NotifyIconW(NIM_MODIFY, &note);
}

void TrayIcon::destroy() {
  if (created_) {
    Shell_NotifyIconW(NIM_DELETE, &data_);
    created_ = false;
  }
  if (icon_ != nullptr) {
    DestroyIcon(icon_);
    icon_ = nullptr;
  }
}

}  // namespace win32
}  // namespace pt

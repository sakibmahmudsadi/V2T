#include "platform/win32/autostart.h"

#include <windows.h>

#include <vector>

#include "platform/win32/paths.h"

namespace pt {
namespace win32 {
namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kValueName[] = L"V2T";

// The executable's path, wide: paths.h's exe_path() is ANSI, which would
// mangle a folder name outside the system code page.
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

bool is_development_build() {
  const std::string marker = join_path(exe_dir(), "..\\CMakeLists.txt");
  return GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool register_autostart(std::string& outcome, std::string& err) {
  // Quoted: the folder may contain spaces, and an unquoted path with spaces
  // in a Run entry is both fragile and a classic hijack vector.
  const std::wstring path = module_path();
  if (path.empty()) {
    err = "cannot read the executable path";
    return false;
  }
  const std::wstring command = L"\"" + path + L"\"";

  HKEY key = nullptr;
  LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0,
                                   KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr);
  if (status != ERROR_SUCCESS) {
    err = "cannot open the Run key (Windows error " + std::to_string(status) + ")";
    return false;
  }

  // Leave an identical entry alone: no write, nothing for Explorer to notice.
  std::vector<wchar_t> current(1024, L'\0');
  DWORD size = static_cast<DWORD>(current.size() * sizeof(wchar_t));
  DWORD type = 0;
  status = RegQueryValueExW(key, kValueName, nullptr, &type,
                            reinterpret_cast<BYTE*>(current.data()), &size);
  const bool exists = status == ERROR_SUCCESS && type == REG_SZ;
  if (exists && _wcsicmp(current.data(), command.c_str()) == 0) {
    RegCloseKey(key);
    outcome = "already registered";
    return true;
  }

  status = RegSetValueExW(key, kValueName, 0, REG_SZ,
                          reinterpret_cast<const BYTE*>(command.c_str()),
                          static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  if (status != ERROR_SUCCESS) {
    err = "cannot write the Run entry (Windows error " + std::to_string(status) + ")";
    return false;
  }
  outcome = exists ? "updated" : "added";
  return true;
}

}  // namespace win32
}  // namespace pt

// Starting V2T when the user signs in.
//
// V2T adds itself to HKCU\Software\Microsoft\Windows\CurrentVersion\Run, the
// per-user list Task Manager shows under "Startup apps". There is no switch in
// the app: the user turns it off in Task Manager, which records that in
// Explorer's own StartupApproved key. V2T never touches StartupApproved, so
// rewriting the Run entry (e.g. after the folder moved) does not undo it.
#pragma once

#include <string>

namespace pt {
namespace win32 {

// True when this executable runs from the source tree (build/ next to
// CMakeLists.txt). Development and test builds must never register themselves
// or change the user's shell settings.
bool is_development_build();

// Points the "V2T" Run entry at this executable. `outcome` says what happened
// ("added", "updated", "already registered"), for the log.
bool register_autostart(std::string& outcome, std::string& err);

}  // namespace win32
}  // namespace pt

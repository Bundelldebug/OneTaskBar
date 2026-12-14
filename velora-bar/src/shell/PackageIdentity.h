#pragma once
#include <string>

namespace otb {

// The app's Windows identity (the OneTaskBar.Desktop sparse package, application "Native"; registered by
// native/tools/Register-NativeIdentity.ps1). Windows notifications can only be read with it.
namespace identity {

// True when this process runs with the package identity.
bool Current();
// C# NotificationIdentity.Bootstrap: an unpackaged start of the copy in <installed app>\Native asks Windows to start
// the "Native" application of the package with the same arguments; returns true when that start was accepted, and the
// caller then exits. Elevated processes and other copies (the build output) keep running unpackaged.
bool Relaunch(const std::wstring& arguments);

std::wstring HandedArguments();  // words left by an elevated start for the shell-made one

}  // namespace identity

}  // namespace otb

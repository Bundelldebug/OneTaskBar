#pragma once
// when the app crashes, the exception and the call stack (offsets in OneTaskBarNative.exe)
// are written to native.log, so the cause can be found from the build's map file.
namespace otb::custom {
void InstallCrashLog();
}

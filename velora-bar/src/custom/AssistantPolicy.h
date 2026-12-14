#pragma once

#include <cstdint>
#include <string_view>

namespace otb::custom::assistant_policy {
using Text = std::wstring_view;
enum class Desktop { None, Strata, LMStudio, OpenCode };

// Exact installed desktop identities, not an inference from a terminal caption or process command line.
// Callers pass lower-case executable basenames and AppUserModelIDs.
inline Desktop Identify(Text file, Text id) {
    if (file == L"strata-desktop.exe" || id == L"ai.strata.desktop") return Desktop::Strata;
    if (file == L"lm studio.exe" || id == L"ai.elementlabs.lmstudio") return Desktop::LMStudio;
    if (file == L"opencode.exe" || id == L"ai.opencode.desktop") return Desktop::OpenCode;
    return Desktop::None;
}
inline bool PlainStop(Text name) {
    return name == L"stop" || name == L"중지" || name == L"정지" || name == L"중단" || name == L"停止";
}
inline bool ComposerMarker(Text value) {
    return value.find(L"composer") != Text::npos || value.find(L"prompt-input") != Text::npos;
}
inline bool Working(Desktop app, Text name, Text id, Text help, bool enabled, bool composer) {
    if (!enabled) return false;
    switch (app) {
    case Desktop::LMStudio:
        return name == L"stop generating" || name == L"stop generation" || name == L"생성 중지" ||
               name == L"생성 중단" || name == L"생성 멈추기" || name == L"生成を停止" || name == L"停止生成";
    case Desktop::Strata:
        return (PlainStop(name) && composer) || name == L"stop chat" || name == L"stop task" || help == L"stop the assistant now" || name == L"stop the assistant now" ||
               name == L"작업 중지" || name == L"작업 중단" || name == L"タスクを停止" || name == L"停止任务";
    case Desktop::OpenCode:
        if (name == L"stop session" || name == L"interrupt session" || name == L"세션 중지" || name == L"세션 중단" ||
            name == L"セッションを停止" || name == L"停止会话") return true;
        // The desktop composer labels its submit button simply "Stop" during a turn. The in-app browser
        // and background shell rows use the SAME label. Do not match those or a global Stop button.
        return PlainStop(name) && (composer || ComposerMarker(id));
    default:
        return false;
    }
}
inline std::uint64_t SessionStart(std::uint64_t now, std::uint64_t previous, bool wasWorking, bool sameWindow) {
    return (wasWorking && sameWindow) ? previous : now;
}
}  // namespace otb::custom::assistant_policy

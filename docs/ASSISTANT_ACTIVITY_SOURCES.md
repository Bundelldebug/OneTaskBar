# Desktop assistant activity sources

Strata, LM Studio and OpenCode Desktop each have a switch in Live activities. They publish to the same activity stream as the existing assistants. The dock may show an indeterminate progress mark during a confirmed turn. Nothing is inferred from CPU usage or from a process merely being open.

A background poll (at most once per three seconds) matches a visible desktop app's exact image name or Windows AppUserModelID. It checks enabled accessibility buttons for the **actual generation control**: Strata's composer *Stop* or *Stop task*, LM Studio's *Stop generating*, or OpenCode Desktop's composer *Stop*. OpenCode uses the same label for its browser and background shell; the generic label is accepted only with composer context. No prompt text, transcript, command line, server credentials or HTTP endpoints are read. The new cards show the app name and elapsed time since detection, not a conversation title.

The terminal-only OpenCode CLI, headless LM Studio requests, unexposed controls (including some minimized/localized application versions), and turns shorter than the poll interval may not be seen. An unavailable accessibility signal means no card, not a guessed turn.

Run the standalone policy fixture with a C++20 compiler, including `native/src`, on `native/tests/AssistantPolicyTests.cpp`. It does not launch any AI client or use a real account. The existing DeX live-card probe checks the three new compact elapsed labels.

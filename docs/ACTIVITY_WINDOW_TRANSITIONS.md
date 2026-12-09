# Live activity window transitions (native Windows)

With window animations enabled in UI 9.5 or Fluid, minimizing a source window can fold it into its visible activity. Opening its card can restore it from that activity. A newly published activity does not minimize, move, launch, or focus anything.

* The provider must report the specific top-level window the operation was observed in, its executable, and its process creation time. The receiver rechecks all three. No fuzzy titles, generic terminal windows, or inferred browser tabs.
* Window-backed AI turns, Samsung app operations, Bixby with a visible source, a Discord call with a disconnect control, and one unambiguous Explorer progress dialog can participate. File-based downloads, process-wide microphone usage alone, headless agents, and notifications without a source window keep their original actions. Clock and media keep their existing routing.
* The front island card, the matching visible dock chip, the selected companion glance, or the matching top-bar chip can be targets. Hidden overflow and unrelated cards cannot. Opening from a duplicate on both bars uses the visible instance nearest the press.
* If there is no captured picture of a minimized window, a Fluid app arrival may unfold it instead. If an animation or its target is unavailable, normal window activation still works. One TaskBar and Windows reduced-motion settings take precedence.
* Regression entry point: OneTaskBarNative.exe --flight-test with an isolated ONETASKBAR_DATA_FOLDER and ONETASKBAR_REPORT_FOLDER. The source fixture uses test-owned colored windows; no real assistant, call, or transfer is opened.

---
version: 1
slug: "source-gui-trayicon-cpp"
primary_target: "Source/Gui/TrayIcon.cpp"
related_targets: ["Source/Gui/TrayMenu.cpp"]
---

## Scope

Tray Control Center: the popup the tray icon opens on right-click, replacing the right-click menu. Left-click keeps quick connect. Mode: Operate. Inherits the established Fluent world of the redrawn settings window (tokens in Source/Gui/SettingsUi.cpp, Segoe UI Variable + locale CJK UI font, system accent).

## Audience and task

iPhone owners using AirPods on Windows, glancing mid-task: read battery for left, right and case; switch noise control; flip conversation awareness, personalized volume and low audio latency; reach AirPods settings, quick connect and exit. Must hold disconnected, AAP-unavailable, single-pod, low-battery and charging states, light and dark, and CJK strings. Must not feel like a phone screen pasted onto Windows, nor like Windows Quick Settings without the iOS character.

## Direction contract

THESIS: The AirPods' own state is the window: three battery rings lead, as the iPhone's battery widget does, and every control sits one click below them. Refuses the category default of a long text menu with submenus.

OWN-WORLD: Fluent window ground #F3F3F3 / #202020, cards #FDFDFD / #2B2B2B with hairline borders, 12px window radius, 10px cards. System accent fills on-state round toggles and the chosen noise mode; success green and critical red only on battery rings. Segoe UI Variable with the locale CJK UI face; 15/13/12px steps; tabular numerals on percentages.

STORY: The user sees at a glance how much charge each pod and the case has and which mode is on, changes mode or a toggle in one click, and leaves through settings or quick connect.

FIRST VIEWPORT: 360px-wide popup anchored above the tray. Header row: device name, connection line, settings icon button. Battery card: three 76px rings (left, right, case) with percent and label. Noise card: four-way segmented control with drawn person icons. Toggle card: three 48px round toggles with labels. Footer: AirPods settings link and quick connect button, quit in an overflow.

FORM: dealt structure 5 of 7 (battery rings as centerpiece), seed:06ae9a15776e6fe5.

FINISH: unreviewed and undocumented is unfinished; this build ends with the finish review, the verdict, DESIGN.md, and every shipping raster carrying its provenance

## Signature interaction

Rings fill from empty to their level when the popup opens (one authored motion, 360ms exponential ease-out), and a charging pod's ring carries a bolt and a slow sweep; choosing a noise mode slides the segment thumb.

## Unresolved

- How the popup is placed when the taskbar is on the left, right or top.
- Whether low audio latency and ear detection belong in the toggle row or only in settings.

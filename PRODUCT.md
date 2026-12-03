# Product

<!-- impeccable:product-schema 1 -->

## Platform

windows

Native Windows desktop app (Qt 6 Widgets, C++). Not a web surface: the app lives in the
notification area and opens small frameless windows from there.

## Users

Apple users who own an iPhone and AirPods and also work on a Windows PC. On the iPhone they get
battery, ear detection and listening-mode control for free; on Windows they want the same
information and the same controls without reaching for the phone.

## Product Purpose

AirPodsDesktop brings the iPhone's AirPods experience to Windows: battery levels in the
notification area and an animated popup when the case opens, automatic ear detection that plays
and pauses media, a low audio latency mode, and the AirPods' own settings (noise control,
conversation awareness, press and hold, accessibility). Success is a Windows user who no longer
picks up the iPhone to check or change anything about their AirPods.

## Positioning

It talks to the AirPods the way an iPhone does. Battery and lid state come from the AirPods'
Bluetooth advertisements; listening modes and the AirPods' settings go over Apple's AAP channel,
reached through the project's own HCI bridge (route C). Generic Bluetooth utilities on Windows
can show a battery percentage at most.

## Operating Context

- Lives in the Windows notification area; the tray icon's menu and popups are the main entry
  points, glanced at mid-task and dismissed.
- Opens a settings window for the AirPods' own settings and the app's preferences.
- Shown alongside other Windows chrome (taskbar, Action Center, Quick Settings), in light and
  dark themes.
- The AirPods come and go: the case opens and closes, pods go in and out of the ears, the
  connection drops and returns. Every surface has connected, disconnected and partial states.

## Capabilities and Constraints

- AAP controls (noise control, conversation awareness, personalized volume, press and hold,
  tone volume, sleep detection) are core features and should reach every user; where the AAP
  channel is unavailable, surfaces say so instead of hiding the feature silently.
- Light, dark and follow-system themes.
- 17 locales, including Chinese, Japanese and Korean; layouts must hold translated strings
  that run longer than English.
- Windows 10 1809 or newer and Windows 11, x64 only; nothing may depend on Windows 11-only
  effects to work.
- The app does not rename the AirPods (removed 2026-12-03: Windows and the iPhone keep the old
  name).
- Undecided: how users without the bridge get AAP controls (installer and distribution of
  route C are not finished).

## Brand Commitments

- Name: AirPodsDesktop. Icon: `Source/Resource/Image/Icon.svg`.
- Open source (GPL-3.0); "Enhance your AirPods experience on Windows".
- AirPods artwork and animations come from Apple's own asset bundles, unedited.

## Evidence on Hand

- Preview animations: `Assets/Preview-Light.gif`, `Assets/Preview-Dark.gif`.
- Model renders and still scenes under `Source/Resource/Video/` and `Source/Resource/Image/`.
- No user testimonials, usage numbers or press; do not invent them.

## Product Principles

1. Feel like the iPhone, live like Windows: match what an iPhone shows about AirPods, in a
   window that behaves like a Windows one.
2. State first: the AirPods' current state (battery, mode, connection) is readable at a glance
   before any control.
3. Never hide a missing capability: when the AirPods, the bridge or AAP is unavailable, say why
   and what to do.
4. One tap for frequent actions: listening-mode changes and toggles are a single interaction
   from the tray.

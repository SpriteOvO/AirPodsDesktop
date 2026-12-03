---
name: AirPodsDesktop
description: The iPhone's AirPods experience, living in the Windows 11 notification area.
colors:
  accent-fallback: "#0067C0"
  accent-light-sample: "#005FB8"
  accent-dark-sample: "#60CDFF"
  window: "#F3F3F3"
  window-dark: "#202020"
  window-border: "#CFCFCF"
  window-border-dark: "#3A3A3A"
  card: "#FDFDFD"
  card-dark: "#2B2B2B"
  card-border: "#E5E5E5"
  card-border-dark: "#1D1D1D"
  divider: "#EAEAEA"
  divider-dark: "#1D1D1D"
  text: "#1A1A1A"
  text-dark: "#FFFFFF"
  text-secondary: "#5F5F5F"
  text-secondary-dark: "#C5C5C5"
  text-tertiary: "#8A8A8A"
  text-tertiary-dark: "#9D9D9D"
  row-hover: "#F6F6F6"
  row-hover-dark: "#323232"
  row-pressed: "#EDEDED"
  row-pressed-dark: "#2E2E2E"
  button-fill: "#FBFBFB"
  button-fill-dark: "#373737"
  button-border: "#E5E5E5"
  button-border-dark: "#424242"
  button-border-bottom: "#CCCCCC"
  button-border-bottom-dark: "#353535"
  segment-track: "#F3F3F3"
  segment-track-dark: "#232323"
  segment-thumb: "#FFFFFF"
  segment-thumb-dark: "#3A3A3A"
  battery-track: "#E0E0E0"
  battery-track-dark: "#3A3A3A"
  toggle-off: "#E6E6E6"
  toggle-off-dark: "#3A3A3A"
  success: "#0F7B0F"
  success-dark: "#6CCB5F"
  critical: "#C42B1C"
  critical-dark: "#FF99A4"
  notice: "#FFF4CE"
  notice-dark: "#433519"
  notice-text: "#6B4B00"
  notice-text-dark: "#FCE100"
  sheet-surface: "#FFFFFF"
  sheet-surface-dark: "#1C1C1E"
  sheet-text: "#1B1B1B"
  sheet-text-dark: "#F2F2F7"
  sheet-battery: "#34C759"
  sheet-battery-alarm: "#FF3B30"
typography:
  page-title:
    fontFamily: "Segoe UI Variable Display, Segoe UI, Microsoft JhengHei UI, Yu Gothic UI, Malgun Gothic, Noto Sans TC, sans-serif"
    fontSize: "20px"
    fontWeight: 600
    lineHeight: 1.3
  title:
    fontFamily: "Segoe UI Variable Display, Segoe UI, Microsoft JhengHei UI, Yu Gothic UI, Malgun Gothic, Noto Sans TC, sans-serif"
    fontSize: "15px"
    fontWeight: 600
    lineHeight: 1.3
  body:
    fontFamily: "Segoe UI Variable Text, Segoe UI, Microsoft JhengHei UI, Yu Gothic UI, Malgun Gothic, Noto Sans TC, sans-serif"
    fontSize: "14px"
    fontWeight: 400
    lineHeight: 1.45
  section:
    fontFamily: "Segoe UI Variable Text, Segoe UI, Microsoft JhengHei UI, Yu Gothic UI, Malgun Gothic, Noto Sans TC, sans-serif"
    fontSize: "13px"
    fontWeight: 600
    lineHeight: 1.3
  label:
    fontFamily: "Segoe UI Variable Text, Segoe UI, Microsoft JhengHei UI, Yu Gothic UI, Malgun Gothic, Noto Sans TC, sans-serif"
    fontSize: "12px"
    fontWeight: 400
    lineHeight: 1.3
  figure:
    fontFamily: "Segoe UI Variable Display, Segoe UI, sans-serif"
    fontSize: "15px"
    fontWeight: 600
    lineHeight: 1.2
    fontFeature: "tnum"
rounded:
  control: "4px"
  button: "6px"
  settings-card: "6px"
  flyout: "8px"
  popup-card: "10px"
  popup-window: "12px"
  sheet-window: "32px"
  full: "9999px"
spacing:
  xs: "4px"
  sm: "6px"
  md: "10px"
  lg: "14px"
  xl: "16px"
components:
  button-standard:
    backgroundColor: "{colors.button-fill}"
    textColor: "{colors.text}"
    rounded: "{rounded.button}"
    height: "32px"
    padding: "0 12px"
  button-standard-hover:
    backgroundColor: "{colors.row-hover}"
  button-standard-pressed:
    backgroundColor: "{colors.row-pressed}"
    textColor: "{colors.text-secondary}"
  button-accent:
    backgroundColor: "{colors.accent-light-sample}"
    textColor: "{colors.segment-thumb}"
    rounded: "{rounded.button}"
    height: "32px"
    padding: "0 12px"
  link-row:
    textColor: "{colors.text}"
    height: "48px"
    padding: "0 16px"
  link-row-hover:
    backgroundColor: "{colors.row-hover}"
  combo-box:
    backgroundColor: "{colors.button-fill}"
    textColor: "{colors.text}"
    rounded: "{rounded.control}"
    height: "30px"
    padding: "0 0 0 11px"
  popup-card:
    backgroundColor: "{colors.card}"
    rounded: "{rounded.popup-card}"
  settings-card:
    backgroundColor: "{colors.card}"
    rounded: "{rounded.settings-card}"
  noise-segment-track:
    backgroundColor: "{colors.segment-track}"
    rounded: "{rounded.popup-window}"
    padding: "3px"
  noise-segment-thumb:
    backgroundColor: "{colors.segment-thumb}"
  round-toggle-off:
    backgroundColor: "{colors.toggle-off}"
    textColor: "{colors.text}"
    rounded: "{rounded.full}"
    size: "48px"
  round-toggle-on:
    backgroundColor: "{colors.accent-light-sample}"
    textColor: "{colors.segment-thumb}"
    rounded: "{rounded.full}"
    size: "48px"
  battery-ring:
    size: "76px"
  notice:
    backgroundColor: "{colors.notice}"
    textColor: "{colors.notice-text}"
    rounded: "{rounded.popup-card}"
    padding: "9px 10px"
---

# Design System: AirPodsDesktop

## Overview

**Creative North Star: "The iPhone's Sheet, Living Like a Windows Window"**

AirPodsDesktop wears the Windows 11 Fluent system the shell already wears: a light-grey or near-black window ground, near-white or charcoal cards drawn with a single hairline, Segoe UI Variable with the locale's own CJK UI face, and the user's system accent as the only chromatic voice. Inside that frame it shows what an iPhone shows about AirPods: Apple's own renders and stills as the popup's scene, drawn glyphs wherever a pod or case is an icon, battery as rings and pills in green and red, listening modes as a person inside a solid, dotted or half-and-half ring. The Windows half decides how windows, cards, buttons and type behave; the iPhone half decides what the AirPods' state looks like.

Surfaces are small, glanced at mid-task from the notification area, and dismissed. Density is compact Windows density (32px buttons, 48px rows, 12-14px labels), and the AirPods' state always leads before any control. Every surface holds connected, disconnected, partial (one pod in the case), charging, low-battery and AAP-unavailable states, in light and dark, with translated strings that run longer than English.

One surface stays deliberately iOS: the case-open device popup (`MainWindow`) is a 32px-radius sheet on Apple's own system greys, with iOS battery pills and an iOS segmented control. It is recorded as it is; new tray surfaces join the Fluent side.

**Key Characteristics:**
- Fluent window and card layering; one hairline per card, no heavy chrome.
- System accent is the only chromatic UI color; green and red belong to battery only.
- Apple's own AirPods artwork, unedited, sits inside the battery read-outs.
- Tabular numerals on every percentage.
- Unavailable capabilities stay visible, dimmed, with a reason.

## Colors

A neutral Fluent grey ladder in two themes, lit by the user's Windows accent, with battery green and critical red held to battery state.

### Primary
- **System Accent** (read live from Windows `UISettings`, then DWM colorization; fallback `accent-fallback`): fills the chosen noise mode's icon disc, on-state round toggles and switches, the primary (accent) button, links, focus outlines and slider fills. Foreground on accent is chosen by contrast (black or white). The prototype's samples are Windows' default accent pair (`accent-light-sample`, `accent-dark-sample`). Hover mixes the accent 10% toward the window ground, pressed 20%.

### Tertiary
- **Battery Green** (`success`, `success-dark`): a battery ring's filled arc, a charging bolt. Nowhere else.
- **Critical Red** (`critical`, `critical-dark`): a battery at or below 20% that is not charging: arc, percentage and label together. In the settings window the same value is the danger button's text.
- **Notice Amber** (`notice`, `notice-text`): the one inline warning banner, used when the AAP control channel does not respond.

### Neutral
- **Window Ground** (`window`, `window-dark`): every Fluent window and popup background; settings window and Control Center.
- **Card Surface** (`card`, `card-dark`) with **Card Hairline** (`card-border`, `card-border-dark`): grouped content. In dark, the hairline is darker than the card, not lighter.
- **Ink** (`text`), **Secondary Ink** (`text-secondary`), **Tertiary Ink** (`text-tertiary`): primary text; captions, status lines and on/off values; dimmed section titles.
- **Row Hover / Pressed** (`row-hover`, `row-pressed`): link rows and standard buttons.
- **Segment Track / Thumb** (`segment-track`, `segment-thumb`): the noise control's track and sliding thumb.
- **Battery Track** (`battery-track`): a ring's unfilled circle.
- **Toggle Off** (`toggle-off`): an off round toggle's disc (hover `#DCDCDC` / `#454545`, pressed `#D4D4D4` / `#4A4A4A`).
- **Sheet Greys** (`sheet-surface`, `sheet-text`, with Theme.cpp's iOS ladder `#F5F5F7` / `#1C1C1E`, `#EEEEEF` / `#2C2C2E`): the device popup only.

### Named Rules
**The Borrowed Accent Rule.** The app owns no brand color. Any accent fill is the user's Windows accent, read at runtime; a hard-coded blue is a fallback, never a choice.

**The Battery Owns Green Rule.** Green and red mean charge level. A toggle, a success message or a mode never borrows them.

## Typography

**Display Font:** Segoe UI Variable Display (with Segoe UI)
**Body Font:** Segoe UI Variable Text (with Segoe UI)
**CJK Face:** the locale's Windows UI face: Microsoft JhengHei UI (zh-TW/HK/MO), Microsoft YaHei UI (other Chinese), Yu Gothic UI then Meiryo UI (Japanese), Malgun Gothic (Korean), then all of them plus Noto Sans TC as fallback so a device name in any script still finds a UI font (`Theme::SystemUiFontCss`).

**Character:** Windows' own system voice, unstyled: weight 600 for anything that names or counts, 400 for everything else.

### Hierarchy
- **Page Title** (600, 20px): the settings window's breadcrumb; the root crumb in secondary ink.
- **Title** (600, 15px, 1.3): a popup's device name, ellipsized on one line.
- **Body** (400, 14px, 1.45): the stylesheet's default for every widget.
- **Section** (600, 13px): card and section headings ("Noise control"); dim variant in tertiary ink.
- **Label** (400, 12px, 1.3): status lines, ring labels, mode and toggle names, hints, on/off values. Chosen mode label goes 600 (the settings window draws it at 11.5px).
- **Figure** (600, 15px, tabular numerals): battery percentages.

### Named Rules
**The No Broken Word Rule.** CJK labels use `word-break: keep-all` and break only at authored points (zero-width spaces in Japanese strings); a label that cannot fit changes the layout, it is never cut mid-word.

## Layout

Small fixed-width surfaces. The Control Center is 360px wide, anchored 12px from the screen edge above the tray, 14px inner padding, cards stacked with a 10px gap. Card interiors use 12-16px padding. Three-up content (left, right, case rings; three toggles) sits on an even three-column grid; the toggle row uses subgrid rows so icons, names and values align across columns whatever a name wraps to.

The settings window lists 48px link rows inside cards; combo boxes are 30px; buttons 32px.

The noise control is four equal columns (icon over label). When any label cannot fit its quarter without breaking a word, the control re-lays as a 2x2 grid with icon beside label, and the thumb moves by row and column. The device popup centers its title on the window and wraps a long name to two lines before shrinking it.

## Elevation & Depth

Tonal layering first: window ground, then cards one step lighter (light) or lighter charcoal (dark), separated by a 1px hairline. Shadows appear only on surfaces that float above other windows (the popup, flyouts, menus, toasts) and under the segment thumb.

### Shadow Vocabulary
- **Popup** (`box-shadow: 0 16px 40px rgba(0,0,0,.16), 0 2px 8px rgba(0,0,0,.08)`; dark `.5` / `.3`): the Control Center, its overflow menu and toasts. Qt surfaces draw an equivalent ringed soft shadow (`PaintShadow`).
- **Thumb** (`box-shadow: 0 1px 3px rgba(0,0,0,.14)`): the noise control's sliding thumb; the settings window's chosen mode disc gets a 2px-spread soft shadow.

### Named Rules
**The Float Earns Shadow Rule.** Only a surface above other windows, or the one moving thumb, casts a shadow. Cards never do.

## Shapes

Gently rounded rectangles at Fluent radii, and full circles for anything that represents a pod, a mode or an on/off state. Radii scale with surface size: 4px controls and flyout items, 6px buttons and settings cards, 8px flyouts and menus, 10px popup cards and the notice, 12px the popup window and segment track (thumb 9px), 32px the iOS device sheet. The settings window's own segment track is 7px with a 5px thumb.

Circles: 76px battery rings (6px stroke, round caps, starting at 12 o'clock), 48px round toggles, 30px mode-icon discs in the popup (24px in the settings window). A disconnected ring's track turns dashed (`3 5`).

## Components

### Buttons
Quiet Windows buttons; the accent appears only on the single forward action.
- **Shape:** 6px radius, 32px tall, 12px side padding, 13px label.
- **Standard:** button fill, 1px border with a darker bottom edge (`button-border-bottom`), the Fluent bevel.
- **Accent:** system accent fill and border, contrast foreground. Used for "Connect" when disconnected, otherwise standard.
- **Hover / Pressed:** hover to `row-hover`; pressed to `row-pressed` with secondary ink. Accent pressed mixes 80% accent with the window ground.
- **Link:** accent-colored text button, 6px radius, faint grey hover (`rgba(127,127,127,.12)`).
- **Icon button:** 32px square, 6px radius, 16px drawn icon in secondary ink, grey hover.

### Cards / Containers
- **Corner Style:** 6px in the settings window, 10px in the Control Center.
- **Background:** `card` on `window`.
- **Border:** 1px `card-border`.
- **Shadow Strategy:** none (see Elevation).

### Inputs / Fields
- **Combo box:** 30px, 4px radius, Fluent bevel border, 34px arrow zone; flyout of 8px radius with 4px-radius items and a 3x16px accent pill on the chosen item; reveals over 170ms, settling 6px.
- **Switch:** Fluent toggle switch, 11.5px-radius track; off is outlined (`#9A9A9A`) with a 14px knob, on fills with accent and a 16px knob.

### Battery Rings (signature)
The iPhone battery widget, drawn in Fluent ink. Three 76px rings (left, right, case) with a drawn pod or case glyph centered inside (never Apple's pictures) and the percentage below in Figure type; no label, the glyph names the part. Arc in battery green, red at 20% or below when not charging; the accessible name carries "Low". Charging adds a bolt before the percentage and a slow 2.8s sweep of a lighter green inside the filled arc. Disconnected: dashed track, em-dash figure, glyph at 35% opacity. Rings fill from empty when the popup opens: 360ms, `cubic-bezier(.16,1,.3,1)`.

**Which battery drawing where.** Rings belong to the glance surfaces, the device popup and the Control Center, where the battery is the point of the surface. The settings window's device card uses a slim 3px bar under each figure, because there the battery is a header above settings, not the subject. Every drawing follows one rule: green, red at 20% or below when not charging, the word "Low" (or a "!" mark where there is no room for the word) next to a low figure, a bolt while charging.

### Noise Control (signature)
A segmented control of the four listening modes with drawn iOS-style person icons. Track `segment-track`, sliding thumb `segment-thumb`; the chosen mode's icon sits in an accent-filled circle with a contrast glyph and its label goes 600. The thumb slides 220ms on `cubic-bezier(.16,1,.3,1)` (settings window: 300ms spring). Arrow keys move the choice. Becomes 2x2 when a label cannot fit. With no known mode (disconnected or AAP unavailable) the thumb and accent disc disappear and the card dims to 45%.

### Round Toggles
Control Center's on/off settings: a 48px circle with a 20px drawn icon, name below, "On"/"Off" value below that. Off fills `toggle-off`, on fills the accent with contrast glyph; hover lightens, pressed darkens and scales the disc to 0.96.

### Notice
The AAP-unavailable banner: notice amber, 10px radius, 12px text, a standard "Repair" button at its end. It appears in place, above the controls it explains.

### Quick Connect Card
The card that reports quick connect beside the tray belongs to the device popup's family, since the two often appear together: the popup's `sheet-surface`, the same 32px corners, title on the close button's row, 24px side margins so text clears the corners.

### Device Popup (iOS sheet)
`MainWindow`: a 32px-radius sheet on `sheet-surface`, bold centered device name, Apple's animation or still scene, iOS battery pills (`sheet-battery` / `sheet-battery-alarm`, 4px border radius, `#8E8E93` / `#636366` outline), an iOS segmented control on the sheet greys. Slides in over 500ms `OutExpo`, out over 250ms `InCubic`; scene changes cross-fade 500ms `InOutSine`.

## Do's and Don'ts

### Do:
- **Do** take every chromatic UI fill from the system accent, with its contrast foreground, and mix it 10% / 20% toward the window ground for hover / pressed.
- **Do** read tokens from `Fluent::Current()` in Qt; a new surface reuses the window, card, hairline, ink and row tokens rather than inventing greys.
- **Do** keep an unavailable AAP setting on screen, dimmed to 45% with an em-dash value, and say why with the notice and a way to fix it.
- **Do** put Apple's own renders and stills, unedited, in the popup's scene, where the AirPods are the subject. Anywhere a pod or case is an icon (the Control Center rings, the settings device card), draw a glyph instead.
- **Do** use tabular numerals for every percentage, and let CJK labels wrap at authored break points, re-laying a control (4-up to 2x2) before breaking a word.
- **Do** give every pressable element a pressed state, and a 2px accent focus outline.

### Don't:
- **Don't** use battery green or critical red for anything but charge level and the danger action.
- **Don't** hide a control because the AirPods, the bridge or AAP is missing.
- **Don't** depend on Windows 11-only effects (Mica, acrylic) for a surface to work; the ground is a flat token.
- **Don't** put shadows on cards; only floating surfaces and the segment thumb cast them.
- **Don't** carry the iOS sheet's 32px radius and Apple greys into new tray or settings surfaces; those join the Fluent side.

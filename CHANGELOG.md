# Changelog

Changes up to v0.7.0 are described in the
[GitHub releases](https://github.com/SpriteOvO/AirPodsDesktop/releases).

## [Unreleased]

Details: [Docs/changes/2026-12-20-review-fixes.md](Docs/changes/2026-12-20-review-fixes.md)

### Fixed

- The AirPods stay bound when Bluetooth is temporarily unavailable.
- Automatic updates work for Windows user names with umlauts or other non-ASCII characters.
- Quitting no longer waits for slow network requests, and no longer races with Bluetooth events.
- The log file is limited in size.
- The low audio latency stream follows the default output device.
- The battery on the taskbar returns after an Explorer restart.
- Ear detection pauses and resumes all playing media sessions.
- Several Windows users can run the application at the same time.
- The tray no longer shows "Waiting for Binding" after binding.
- "Restore Defaults" keeps the bound device.
- Downloaded installers are removed, and portable copies no longer run the installer.

### Changed

- Updated the vcpkg baseline from December 2021 to October 2026, including curl 8.23.0.

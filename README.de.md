<h1 align="center">
    <a href="https://github.com/SpriteOvO/AirPodsDesktop"><img src="/Source/Resource/Image/Icon.svg" alt="Icon" width="128"></a>
    <br>
    AirPodsDesktop
</h1>
<p align="center">Mehr aus deinen AirPods unter Windows herausholen</p>
<p align="center">
    <a href="https://github.com/SpriteOvO/AirPodsDesktop/actions/workflows/windows.yml">
        <img src="https://github.com/SpriteOvO/AirPodsDesktop/actions/workflows/windows.yml/badge.svg"/>
    </a>
    <a href="https://github.com/SpriteOvO/AirPodsDesktop/releases">
        <img src="https://img.shields.io/github/v/release/SpriteOvO/AirPodsDesktop?include_prereleases"/>
    </a>
    <a href="https://github.com/SpriteOvO/AirPodsDesktop/releases">
        <img src="https://img.shields.io/github/downloads/SpriteOvO/AirPodsDesktop/total.svg"/>
    </a>
    <a href="https://github.com/SpriteOvO/AirPodsDesktop/compare">
        <img src="https://img.shields.io/badge/PRs-welcome-brightgreen.svg"/>
    </a>
    <a href="/LICENSE">
        <img src="https://img.shields.io/badge/license-GPLv3-yellow.svg"/>
    </a>
</p>
<p align="center"><a href="/README.md">English</a> | <a href="/README-CN.md">简体中文</a> | <a href="/README-TW.md">繁體中文</a> | Deutsch</p>

## Vorschau

| Helles Design | Dunkles Design |
| :---: | :---: |
| <img src="/Assets/Preview-Light.gif" alt="Animation des hellen Fensters" width="360"> | <img src="/Assets/Preview-Dark.gif" alt="Animation des dunklen Fensters" width="360"> |

## Funktionen

* Akkustand im Infobereich der Taskleiste.
* Automatische Ohrerkennung mit Steuerung der Medienwiedergabe.
* Modus für niedrige Audiolatenz.
* Animierte Gerätefenster im hellen, dunklen oder Systemdesign.

## Systemanforderungen

Offizielle Builds unterstützen Windows 10 ab 1809 und Windows 11 auf x64. 32-Bit-Windows und ARM64
werden nicht unterstützt. Wer noch die Qt-5-/Win32-Version nutzt, kann über das Update in der App
umsteigen und behält seine Einstellungen.

## Bauen und testen

Voraussetzungen, Build-Befehle und Tests stehen in der [Build-Anleitung](/Docs/Build.md) (Englisch).

## Mitmachen

*AirPodsDesktop* ist ein Open-Source-Projekt. So kannst du beitragen:

* [Ein Issue eröffnen](https://github.com/SpriteOvO/AirPodsDesktop/issues/new/choose), um Fehler zu melden oder Funktionen vorzuschlagen.
* [Einen Pull Request stellen](https://github.com/SpriteOvO/AirPodsDesktop/compare), um Fehler zu beheben, die Dokumentation zu verbessern oder Funktionen zu ergänzen.
* [In weitere Sprachen übersetzen](/CONTRIBUTING.md#-translation-guide) oder [vorhandene Übersetzungen verbessern](/CONTRIBUTING.md#-translation-guide).

## Abhängigkeiten von Drittanbietern

* [Qt 6.8.3](https://www.qt.io/download-qt-installer) ([LGPLv3 License](https://doc.qt.io/qt-6/lgpl.html))
* [spdlog](https://github.com/gabime/spdlog) ([MIT License](https://github.com/gabime/spdlog/blob/v1.x/LICENSE))
* [cxxopts](https://github.com/jarro2783/cxxopts) ([MIT License](https://github.com/jarro2783/cxxopts/blob/master/LICENSE))
* [cpr](https://github.com/whoshuu/cpr) ([MIT License](https://github.com/whoshuu/cpr/blob/master/LICENSE))
* [json](https://github.com/nlohmann/json) ([MIT License](https://github.com/nlohmann/json/blob/develop/LICENSE.MIT))
* [SingleApplication](https://github.com/itay-grudev/SingleApplication) ([MIT License](https://github.com/itay-grudev/SingleApplication/blob/master/LICENSE))
* [pfr](https://github.com/boostorg/pfr) ([BSL-1.0 License](https://github.com/boostorg/pfr/blob/develop/LICENSE_1_0.txt))
* [magic_enum](https://github.com/Neargye/magic_enum) ([MIT License](https://github.com/Neargye/magic_enum/blob/master/LICENSE))
* [stacktrace](https://github.com/boostorg/stacktrace) ([BSL-1.0 License](https://www.boost.org/LICENSE_1_0.txt))
* [Inter](/Source/Resource/Font/Inter/LICENSE.txt) (SIL Open Font License 1.1)
* [Noto Sans TC](/Source/Resource/Font/NotoSansTC/LICENSE.txt) (SIL Open Font License 1.1)

## Danksagung

* [OpenPods](https://github.com/adolfintel/OpenPods)
* [Discontinued Privacy: Personal Data Leaks in Apple Bluetooth-Low-Energy Continuity Protocols](https://hal.inria.fr/hal-02394619/document)
* [MagicPods](https://magicpods.app/)

<div align="center">

<img src="docs/images/logo.png" alt="" width="96">

# StartMenu

A tile Start menu and a taskbar of your own for Windows 11. Free and open source.

**English** · [Русский](README.ru.md)

**[Download](https://github.com/NKF-XXX/StartMenu/releases)** · **[Try it in the browser](https://nkf-xxx.github.io/StartMenu/)** · [Report a bug or an idea](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=readme)

[![Latest release](https://img.shields.io/github/v/release/NKF-XXX/StartMenu?include_prereleases&label=release)](https://github.com/NKF-XXX/StartMenu/releases)
[![License](https://img.shields.io/github/license/NKF-XXX/StartMenu)](LICENSE)

</div>

<img src="docs/images/2.0/hero_en.webp" width="100%" alt="StartMenu: the four squares of the logo become the tiles of the menu, then tiles are dragged and resized, a shortcut is dropped in, an icon becomes a GIF, a picture covers a whole tile, widgets open and move inside, islands are switched on; the sound window sets the volume of every app, turns on Bluetooth and shows the headphone charge, the network window shows speed and Wi-Fi networks; song lyrics light up word by word above the player, short-lived islands come and go on the taskbar, and the weather opens hour by hour">

<sub>Built from the <a href="https://nkf-xxx.github.io/StartMenu/">live model on the site</a>, with made-up apps and data. The real program is below.</sub>

<details>
<summary>See it in use: player, widgets and taskbar, 54 seconds</summary>

**Player and widgets.** The cover lights the menu, widgets fold into small squares and move from side to side.

<img src="docs/images/2.0/film_en.webp" alt="The player over the menu lights up, folds and comes back; volume sliders move; widgets fold and are dragged to the other side">

**Taskbar.** Volume of every app, internet speed, weather, tasks and a timer, one click away. Everything on it can be dragged.

<img src="docs/images/2.0/film_bar_en.webp" alt="A click on the solid taskbar opens the volume mixer, internet speed, a calendar with weather and a timer; an island is dragged along the bar">

</details>

<img src="docs/images/2.0/desk.webp" alt="StartMenu on a real desktop: tiles, a player and a solid taskbar over the wallpaper">

<sub>A real desktop in daily use: Studio style, 0 % opacity with blur, solid taskbar. The track, cities and other personal details are blurred.</sub>

The [project page](https://nkf-xxx.github.io/StartMenu/) has a working model of the menu and the taskbar: change the style and opacity, drag the islands, then decide whether you want the real thing.

## What it does

**Start menu.** Tiles in four sizes, groups, folders and layers. Press <kbd>Win</kbd> and type to find apps, Windows settings, files and open windows. The same field does sums, converts units and understands text typed in the wrong keyboard layout. Click the empty field to see your last six searches; they stay on this computer and can be turned off. A *scene* is one tile that opens a set of programs and arranges their windows.

**Taskbar (optional).** Replaces the Windows taskbar while StartMenu is running, at any edge of the screen, with auto-hide if you want it. It is made of islands: apps, tray, clock, player, sound, timer, notes, network speed and more. Add the ones you need and drag them into place. Developers can write their own islands: a folder with `island.json` and, if needed, a script.

<img src="docs/images/2.0/bars_en.webp" alt="A solid strip, islands and one plate">

<sub>One taskbar, three shapes: a solid strip, islands, one plate.</sub>

**Several monitors (new, not yet tested on two real screens).** Another monitor can show a copy of the main bar without the tray, only the Start button, or its own set of islands. By default it keeps the Windows taskbar. If you have two monitors, [tell us how it works](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=readme).

**Widgets.** Clock and calendar with tasks, player, volume mixer, system monitor, weather, notes, timer, clipboard history, file shelf, days left, electricity, AI limits. They sit next to the menu, inside it, or on the desktop.

<img src="docs/images/2.0/widgets_en.webp" alt="Widgets next to the menu">

<sub>Widgets stand next to the menu: system monitor, clock and calendar.</sub>

**Look.** Five styles (Classic, Studio, Bento, Fluent, Glass), dark and light themes, background opacity from 0 to 100 %, and tiles with or without names. **Studio is the most polished**; the other styles may have rough edges, and [reports](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=readme) about them help.

<img src="docs/images/2.0/menu_en.webp" alt="Studio style, light theme">

<sub>The same Studio style in the light theme. The folders are made up.</sub>

<table><tr><td width="33%"><img src="docs/images/2.0/clear_en.webp" alt="Opacity 0 % with blur"><br>Opacity 0 % with blur</td><td width="33%"><img src="docs/images/2.0/nolab_en.webp" alt="Tiles without names"><br>Tiles without names</td><td width="33%"><img src="docs/images/2.0/strip_en.webp" alt="A solid taskbar"><br>A solid taskbar</td></tr></table>

<details>
<summary>The other four styles</summary>
<br>

<table><tr><td width="50%"><img src="docs/images/2.0/style_classic_en.webp" alt="Classic"><br>Classic</td><td width="50%"><img src="docs/images/2.0/style_bento_en.webp" alt="Bento"><br>Bento</td></tr><tr><td width="50%"><img src="docs/images/2.0/style_fluent_en.webp" alt="Fluent"><br>Fluent</td><td width="50%"><img src="docs/images/2.0/style_glass_en.webp" alt="Glass"><br>Glass</td></tr></table>

</details>

**Your own icons.** Right-click a tile or a taskbar icon → **Change icon…**, then pick a PNG, JPG, ICO or GIF. The icon changes both in the menu and on the taskbar; **Restore the usual icon** brings the old one back.

**Moving icons.** A GIF plays in the menu while it is open, and on the taskbar. In **Animations** you choose when: always, under the cursor or never, separately for the menu and the taskbar. A GIF longer than 10 seconds is cut.

**Animations.** The icon under the pointer grows smoothly; its size and speed can be changed. All animations are in one section and can be turned off at once.

**Updates.** When a new version is out, click the version number to see the release date and what is new, then update.

**Settings.** Search by ordinary words, a list of everything you have changed, and undo after a reset.

<img src="docs/images/2.0/settings_en.webp" alt="Settings window" width="720">

**12 languages.** English, Русский, Українська, Deutsch, Français, Español, Italiano, Português, Polski, Türkçe, 中文, 日本語.

## Install

**Requirements:** Windows 11, 64-bit. Tested on version 26H2, on one computer. Other versions of Windows 11 should work but have not been checked.

1. Download `StartMenu-<version>.exe` from [Releases](https://github.com/NKF-XXX/StartMenu/releases).
2. Run it. **The installer is not signed yet**, so Windows may show “Windows protected your PC”. If you downloaded the file from this repository, choose **More info → Run anyway**. If you would rather not, [build it from source](#build-from-source).
3. Choose **Menu only** or **Menu and taskbar**. The next steps set the look, apps and widgets.

<img src="docs/images/2.0/wizard_en.webp" alt="First page of the setup wizard" width="720">

It installs for your user only, into `%LOCALAPPDATA%\Programs\StartMenu`, without administrator rights. Two optional features ask for them once: opening the menu over administrator windows, and a faster start at sign-in.

[Code signing policy](docs/CODE_SIGNING.md)

## Good to know

<details>
<summary><b>How do I get the Windows Start menu and taskbar back?</b></summary>

The Windows Start menu is always on <kbd>Ctrl</kbd>+<kbd>Esc</kbd>. If you do not like it, *Settings → Startup and games → Restore as it was* brings back the Windows Start menu and taskbar with one button. Your tiles are kept.

To close StartMenu and bring back the Windows taskbar, right-click the StartMenu icon and choose **Exit**. If something hangs, <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>Shift</kbd>+<kbd>R</kbd> releases the Win key and closes StartMenu.

To uninstall: *Settings → Apps → Installed apps → StartMenu → Uninstall*.
</details>

<details>
<summary><b>How much memory does it use?</b></summary>

About 70 MB in total (private memory of four processes) with the taskbar on and the menu kept ready, measured on one computer in December 2026. It depends on your widgets and islands.
</details>

<details>
<summary><b>What does it send over the network?</b></summary>

No telemetry, no accounts, no ads. These are all the requests StartMenu makes itself:

| When | Where | What is sent |
|---|---|---|
| Update check, on by default, at most every 30 minutes | `api.github.com` | A request for the list of releases. Can be turned off in settings |
| Installing an update | GitHub | A request for the installer |
| You turn on lyrics above the taskbar | `lrclib.net` | Title, artist and length of the song that is playing |
| You pin a website | That website | A request for its icon |
| You turn on weather or search for a city | `open-meteo.com` | The city name or its coordinates |
| You link a calendar | The address you entered | A request for the calendar file |
| You turn on AI limits and allow it | `api.anthropic.com`, `chatgpt.com` | The sign-in token of Claude Code or Codex already stored on your PC, sent only to its own service |

Searching the web opens your browser. So does the feedback form (**About and language → Write**, or the menu of the tray icon), and only when you choose it: the link carries the version, the menu style and your language. No account is needed. Clipboard history, notes and tasks stay on your computer.
</details>

<details>
<summary><b>How do I move everything to another PC?</b></summary>

In settings, save everything to a file and open it on the other computer. It contains the menu, look, taskbar and widgets, without personal data such as the calendar link. Your own icons are not included yet.
</details>

## How it is made

All of the code was written by the AI assistant [Claude Code](https://claude.com/claude-code). It is directed and tested by a person who is not a professional programmer. The code is open, so you can check it, and if something looks wrong, [tell us](https://nkf-xxx.github.io/StartMenu/feedback.html?lang=en&info=readme).

## Build from source

Visual Studio 2022 (C++) and Qt 6.8.3 `msvc2022_64` in `C:\Qt`:

```bat
build.cmd
pwsh -File installer\make-installer.ps1
```

More in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) (in Russian) and [Contributing](.github/CONTRIBUTING.md).

## License

[GPL-3.0](LICENSE) · [Code signing policy](docs/CODE_SIGNING.md) · [Privacy](docs/CODE_SIGNING.md#privacy)

<sub>Not affiliated with Microsoft. Windows is a trademark of Microsoft Corporation.</sub>

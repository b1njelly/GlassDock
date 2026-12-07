# GlassDock

> **🚀 Big update coming tomorrow!** New Claude status widget, CPU & RAM monitor, clipboard history and customization with a right-click. [Read the announcement →](https://github.com/b1njelly/GlassDock/issues/1)

[![GlassDock – coming tomorrow](docs/teaser.png)](https://github.com/b1njelly/GlassDock/issues/1)

A macOS-style dock for Windows 11 that replaces the Windows taskbar.
Native C++20 with Win32, Direct2D and DirectComposition: no Electron, no .NET, no third-party libraries.
One ~570 KB `.exe`, no installer, no admin rights, **0 % CPU when idle**.

<p align="left">
  <a href="https://ko-fi.com/b1njelly"><img alt="Support GlassDock on Ko-fi" src="https://img.shields.io/badge/Support_GlassDock-Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white"></a>
  <a href="../../releases/latest"><img alt="Download" src="https://img.shields.io/github/v/release/b1njelly/GlassDock?style=for-the-badge&label=Download&color=5AA2FF"></a>
</p>

![GlassDock](docs/dock.png)

**Hover hill**

![Hover hill](docs/hover.gif)

**Live window preview**

![Window preview](docs/preview.png)

*Deutsche Version: [README.de.md](README.de.md)*

## Download

Grab `GlassDock-vX.Y.Z.zip` from the [Releases](../../releases) page, unzip it anywhere and run `GlassDock.exe`.

> Windows SmartScreen may warn about an unknown publisher because the exe is not code-signed.
> Click **More info → Run anyway**, or build it yourself from source (see below).

## Features

- **Glass look:** acrylic blur behind the dock, rounded corners, follows the system dark/light mode.
- **Running and pinned apps** appear instantly.
  - Windows are tracked through shell events, with no polling.
  - Grouped by program or AppUserModelID (Store apps).
  - A dot marks running apps.
- **Click:**
  - launches the app or brings its window to the front;
  - minimizes it if it is already active;
  - cycles through the windows if there are several.
- **Genie effect (like macOS):** windows are sucked into their icon when you minimize from the dock, and pulled back out when you restore.
  - The window is captured in the background as soon as the mouse reaches the dock, so the effect starts without delay.
  - The built-in Windows minimize animation also flies into the right dock icon.
- **Animations:**
  - a springy "hill" that bulges the top edge of the glass under the mouse (shape adapted from [Lucent](https://github.com/Ayoub-Yone/Lucent)), or classic magnification (`HoverHill=0`);
  - bounce on app launch;
  - a single bounce when an app wants attention (flashing taskbar button);
  - icons fade in and out.
- **Live window previews:** rest the mouse on a running app's icon to see live thumbnails of all its windows, with titles.
  - Click a thumbnail to bring that window forward (minimized windows come back with the genie effect).
  - × or the middle mouse button closes a window.
  - While the preview is open, it switches instantly when you move to another icon.
- **Badges and progress, just like the taskbar:** overlay icons (e.g. unread counters from Discord or Outlook) show at the top right of the icon, and progress bars (downloads, file copies) show at the bottom: green normally, yellow when paused, red on error.
- **Jump lists in the right-click menu:** recent files and folders, the app's own categories (e.g. "Most visited" in browsers) and tasks (e.g. "New incognito window").
- **Right-click menu in the dock's glass style:** Open / New window, Keep in Dock / Remove from Dock, Close all windows, Quit. It is keyboard friendly. Right-click an empty spot for the GlassDock menu, with Task Manager at the top.
- **Mouse wheel over an icon:** scroll up to bring the app forward or cycle its windows, scroll down to minimize it.
- **Drag files onto the dock:**
  - drop a file on an app icon to open it with that app;
  - hold it on the icon for about a second to bring the app forward, then drop the file straight into its window;
  - drop a program (`.exe`) or shortcut on an empty spot to pin it.
- **Reorder by drag & drop:** neighbours make room, and the order of pinned apps is saved.
- **Widget area:** notification area (tray icons), media controls, Wi-Fi, volume, battery, clock and date.
- **Replaces the taskbar:**
  - The Windows taskbar is hidden. The dock reserves its space as an AppBar, so maximized windows do not cover it.
  - The taskbar is restored on quit, on a crash and on sign-out.
  - A tiny watchdog process brings it back even if GlassDock is killed.
- **More options:** Start button (opens the Start menu), auto-hide, monitor selection, start with Windows, hide for fullscreen apps.

## Usage

- **Start:** run `GlassDock.exe`. Only one instance runs at a time.
- **Tray menu** (GlassDock icon in the dock's notification area):
  - Hide / restore taskbar
  - Auto-hide dock
  - Show Start button
  - Monitor
  - Start with Windows
  - Edit / reload settings
  - Quit
- **Emergency:** if the taskbar is ever missing after a problem, run

  ```powershell
  .\GlassDock.exe --restore-taskbar
  ```

  or double-click `restore-taskbar.bat`, which also restarts Explorer.

### Settings

Settings live in `%APPDATA%\GlassDock\settings.ini`.

| Key (`[Dock]`)    | Default | Meaning                                                              |
|-------------------|---------|----------------------------------------------------------------------|
| `IconSize`        | 36      | Icon size in pixels (at 100 % scaling)                               |
| `HoverHill`       | 1       | 1 = hill under the mouse, icons keep their size; 0 = magnify icons   |
| `MaxIconSize`     | 50      | Size of the icon right under the mouse (only with `HoverHill=0`)     |
| `MagnifyRadius`   | 3       | How many neighbouring icons grow too (only with `HoverHill=0`)       |
| `GenieMinimizeMs` | 550     | Duration of the genie effect when minimizing (ms)                    |
| `GenieRestoreMs`  | 600     | Duration of the genie effect when restoring (ms)                     |
| `HideTaskbar`     | 1       | Hide the Windows taskbar                                             |
| `AutoHide`        | 0       | Auto-hide the dock                                                   |
| `StartButton`     | 1       | Show the Start button in the dock                                    |

- **Pinned apps** are stored in `[Pinned]` and `[Pinned.N]`.
- **`[Taskbar]`** remembers the original taskbar state. Do not edit this section by hand.

## Building

Requirements: Visual Studio 2022 (or the Build Tools) with "Desktop development with C++", the Windows SDK and CMake ≥ 3.25.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

Output: `build\Release\GlassDock.exe`. It is statically linked (`/MT`) and needs no redistributables.

The Debug build (`--config Debug`) writes log messages prefixed with `[GlassDock]` via `OutputDebugStringW` (visible in DebugView or a debugger). The Release build logs nothing.

## Performance

Measured on Windows 11 build 26300, Intel Arc graphics, 2880×1800 at 200 %, Release build, five running apps, widget area on. RAM is the "private working set" from Task Manager (Details).

| Measurement                                   | Result                                                |
|-----------------------------------------------|-------------------------------------------------------|
| RAM idle, right after start                   | **27.8 MB**                                           |
| RAM idle, after genie animations              | **~30 MB**                                            |
| RAM idle, after using menus / window previews | **~32 MB** (one-time, mostly driver graphics memory)  |
| CPU idle                                      | **≈ 0 %** (15 ms in 30 s)                             |
| CPU while the mouse moves over the dock       | ≈ 19 % of one core (2.4 % of 8 cores), 60 fps         |
| CPU after every animation                     | back to 0 % immediately (blocking `GetMessage`)       |
| Genie effect                                  | starts after 25–40 ms, ~2 ms per frame, 60 fps        |
| EXE size                                      | **~570 KB**                                           |

About 18 MB of the idle RAM is D3D11, Direct2D and the graphics driver before the dock draws anything.

## Known limitations

- **Genie effect only for dock clicks.** When a window is minimized from its own title bar, the Windows animation runs instead (it still flies into the correct dock icon). Windows that cannot be captured with `PrintWindow` (some games, protected video) show up black or empty in the effect.
- **Dropping a file onto Microsoft Paint** currently restarts Paint instead of opening the file. Other apps work.
- The order of unpinned (only running) apps is not saved.
- **Indeterminate progress** is shown as a calm, half-transparent bar without a running animation, to keep idle CPU at 0 %.
- **Auto-hide:** the hidden dock does not slide out when you drag a file to the screen edge.
- **Jump lists** use the shell's undocumented `ApplicationResolver` to find an app's ID (like the taskbar does). Pinned jump list entries are not shown separately.
- Badges and progress only work while the taskbar is hidden. If it stays visible, it keeps showing that information.
- **Hiding the taskbar relies on undocumented behaviour** (`Shell_TrayWnd` plus an AppBar). Windows updates may change it. If anything goes wrong, use `--restore-taskbar`. Explorer restarts are detected.
- **Blur** uses the undocumented `SetWindowCompositionAttribute` acrylic on Windows 11. The official DWM backdrop turns grey because the dock is never the active window.
- **Multi-monitor:** the dock appears on exactly one monitor (selectable). Other monitors get no dock, but their taskbar is hidden too.
- The UI (menus) is currently in German.
- Tested only on Windows 11 with Intel graphics. Windows 10 22H2 is intended but untested.

## Support

GlassDock is free and open source, and it stays that way: no ads, no tracking, no paywall.
If it makes your desktop a little nicer, you can buy me a coffee. It helps me keep fixing bugs and building new features. ☕💙

<a href="https://ko-fi.com/b1njelly"><img height="42" alt="Buy me a coffee on Ko-fi" src="https://ko-fi.com/img/githubbutton_sm.svg"></a>

Not in the mood to spend money? A ⭐ on GitHub helps too.

## License

[MIT](LICENSE). Animation curves adapted from Lucent (MIT), see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

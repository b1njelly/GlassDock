# GlassDock

A macOS-style dock for Windows 11 that replaces the Windows taskbar.
Native C++20 with Win32, Direct2D and DirectComposition: no Electron, no .NET, no third-party libraries.
One ~800 KB `.exe`, no installer, no admin rights, **0 % CPU when idle**.

<p align="left">
  <a href="https://ko-fi.com/b1njelly"><img alt="Support GlassDock on Ko-fi" src="https://img.shields.io/badge/Support_GlassDock-Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white"></a>
  <a href="../../releases/latest"><img alt="Download" src="https://img.shields.io/github/v/release/b1njelly/GlassDock?style=for-the-badge&label=Download&color=5AA2FF"></a>
</p>

## ✨ New in 1.3.2

- **Restart from the dock:** right-click an empty spot → **Restart GlassDock**.

### New in 1.3.1

- **Admin prompts work from the dock:** the shield of a waiting Windows admin (UAC) prompt, and windows of programs running as administrator, now open when you click them.

### New in 1.3

- **Quick search** for apps and files: press **Alt+Space**.
- **New widgets:** timer, notes with checkboxes, microphone mute and keep awake.
- **Month calendar** when you click the clock.
- **Folders in the dock:** pin Downloads and friends and see the newest files.
- **Theme editor** for your own colors, and **three profiles** (work, gaming, recording).

[All changes in the release notes →](../../releases/tag/v1.3.2)

![GlassDock](docs/dock.png)

**Hover hill**

![Hover hill](docs/hover.gif)

**Live window preview**

![Window preview](docs/preview.png)

**Quick search (Alt+Space)**

![Quick search](docs/search.png)

**Month calendar (click the clock)**

![Month calendar](docs/calendar.png)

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
  - cycles through the windows if there are several;
  - also opens admin windows and the waiting UAC prompt (the shield), like the taskbar.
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
- **Right-click menu in the dock's glass style:** Open / New window, Keep in Dock / Remove from Dock, Close all windows, Quit. It is keyboard friendly. Right-click an empty spot for the GlassDock menu, with Task Manager at the top and **Restart GlassDock** at the bottom.
- **Mouse wheel over an icon:** scroll up to bring the app forward or cycle its windows, scroll down to minimize it.
- **Drag files onto the dock:**
  - drop a file on an app icon to open it with that app;
  - hold it on the icon for about a second to bring the app forward, then drop the file straight into its window;
  - drop a program (`.exe`) or shortcut on an empty spot to pin it;
  - drop a folder anywhere except on an app icon to pin it.
- **Reorder by drag & drop:** neighbours make room, and the order of pinned apps is saved.
- **Quick search:** **Alt+Space** (or Ctrl+Space, or off) finds apps and files from Desktop, Documents, Downloads, Pictures, Music and Videos. Enter opens, Ctrl+Enter shows a file in its folder. The index is built only when you open the search.
- **Folders in the dock:** right-click an empty spot → **Pin folders ›** for Downloads, Desktop, Documents or Pictures, or drag any folder onto the dock. A click lists the 10 newest entries.
- **Widget area:** media controls, Wi-Fi, volume, battery, clock and date. The arrow next to them opens the notification area as an icon grid above the dock; left- and right-click work like in the taskbar.
- **Calendar:** click the clock for a month view with week numbers. Arrows or mouse wheel change the month, and **Notifications** opens the Windows notification center. It does not show appointments.
- **Timer:** presets from 1 to 60 minutes, pause or add a minute; a notification tells you when time is up. A running timer does not survive a restart of the dock.
- **Notes:** up to 10 short notes with checkboxes, saved in `%APPDATA%\GlassDock\notes.txt`.
- **Microphone mute:** one click mutes or unmutes the default microphones; red means muted. Hiding the widget does not unmute.
- **Keep awake:** one click stops sleep and screen-off until you click again or quit.
- **Themes:** Match Windows, Midnight, Graphite, Rose, Forest, Sunset and Frost (settings → **Themes**, or `Theme=` in `settings.ini`), plus your own colors in the **Editor**.
- **Profiles:** work, gaming and recording each remember widgets, theme and auto-hide. Switch in the dock menu.
- **Claude widget:** shows what [Claude Code](https://claude.com/claude-code) is doing: *working…* (spinning icon), *waiting for you* (orange), *done ✓* (green). Click it to bring the Claude window forward. Needs a one-time hook setup, see [Claude widget](#claude-widget).
- **System monitor:** CPU and RAM bars that turn orange from 70 % and red from 90 %. Click to open Task Manager. It samples every 2 s, and only while the dock is visible.
- **Clipboard history:** the last 10 copied texts, kept in memory only and never written to disk. Content that password managers mark as private is skipped. Click an entry to paste it into the window you were typing in.
- **Settings window** in the dock's glass style (right-click the dock → **Settings …**):
  - **Widgets:** a switch for every widget.
  - **Dock:** sliders for icon size, magnification and genie speed, hill or magnify, auto-hide, Start button.
  - **Editor:** sliders for the glass color, opacity and accent of your own theme.
  - **Profiles:** switch between profiles and save the current setup into one.
  - **General:** language (Auto, German, English), search shortcut, start with Windows, hide the taskbar, monitor, open or reload `settings.ini`, quit.
  - Every change applies live while you drag; it is saved when you let go.
- **Quick right-click tweaks:** **Widgets ›** in the dock menu turns widgets on or off, and right-clicking a widget hides just that one.
- **Replaces the taskbar:**
  - The Windows taskbar is hidden. The dock reserves its space as an AppBar, so maximized windows do not cover it.
  - The taskbar is restored on quit, on a crash and on sign-out.
  - A tiny watchdog process brings it back even if GlassDock is killed.
- **More options:** Start button (opens the Start menu), auto-hide, monitor selection, start with Windows, hide for fullscreen apps.

## Usage

- **Start:** run `GlassDock.exe`. Only one instance runs at a time.
- **Settings:** right-click the dock → **Settings …**, or run `GlassDock.exe --settings` (also works as a shortcut).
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
| `Language`        | auto    | `auto` follows Windows (German, otherwise English), `de` or `en`     |
| `SearchHotkey`    | 1       | 0 = off, 1 = Alt+Space, 2 = Ctrl+Space                               |

- **Widgets** are switched on and off in `[Widgets]`: `Tray`, `Media`, `Claude`, `SystemMonitor`, `Clipboard`, `Timer`, `Notes`, `Microphone`, `KeepAwake`, `Status`, `Clock` (1 = shown). The settings window changes these for you.
- **Pinned apps** are stored in `[Pinned]` and `[Pinned.N]`.
- **`[Taskbar]`** remembers the original taskbar state. Do not edit this section by hand.

### Claude widget

Claude Code reports its state to GlassDock through [hooks](https://docs.claude.com/en/docs/claude-code/hooks).

1. Add the following to `%USERPROFILE%\.claude\settings.json`. Replace `C:/path/to/GlassDock.exe` with the real path, using forward slashes. If the file already has settings, merge the `"hooks"` block into it.

   ```json
   {
     "hooks": {
       "UserPromptSubmit": [ { "hooks": [ { "type": "command", "command": "\"C:/path/to/GlassDock.exe\" --claude-hook", "timeout": 5 } ] } ],
       "PostToolUse":      [ { "matcher": "*", "hooks": [ { "type": "command", "command": "\"C:/path/to/GlassDock.exe\" --claude-hook", "timeout": 5 } ] } ],
       "Notification":     [ { "hooks": [ { "type": "command", "command": "\"C:/path/to/GlassDock.exe\" --claude-hook", "timeout": 5 } ] } ],
       "Stop":             [ { "hooks": [ { "type": "command", "command": "\"C:/path/to/GlassDock.exe\" --claude-hook", "timeout": 5 } ] } ],
       "SessionEnd":       [ { "hooks": [ { "type": "command", "command": "\"C:/path/to/GlassDock.exe\" --claude-hook", "timeout": 5 } ] } ]
     }
   }
   ```

2. Restart Claude.

`--claude-hook` only writes a tiny state file per session to `%USERPROFILE%\.glassdock\claude\`, and the dock watches that folder without polling. It does not go in AppData on purpose: Windows redirects AppData writes from the Claude desktop app (a Store app) into its private package folder, where the dock would never see them.

#### Usage limits

The widget also shows how much of your 5-hour and weekly limit is used. GlassDock asks the Claude Code command line (`claude -p /usage`) in the background: every 5 minutes, and at most once a minute while Claude is working. This is a local command, not a model request, and it also covers usage from the desktop app. It needs a Claude subscription and the [Claude Code CLI](https://code.claude.com/docs/en/setup), signed in.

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
| RAM idle, 1–2 min after start (v1.1, all widgets on) | **~37 MB**                                     |
| RAM idle, right after start (v1.0, no widgets) | 27.8 MB                                              |
| RAM idle, after genie animations (v1.0)       | ~30 MB                                                |
| RAM idle, after menus / window previews (v1.0) | ~32 MB (one-time, mostly driver graphics memory)     |
| CPU idle                                      | **≈ 0 %** (15 ms in 30 s)                             |
| CPU while the mouse moves over the dock       | ≈ 19 % of one core (2.4 % of 8 cores), 60 fps         |
| CPU after every animation                     | back to 0 % immediately (blocking `GetMessage`)       |
| Genie effect                                  | starts after 25–40 ms, ~2 ms per frame, 60 fps        |
| RAM idle, shortly after start (v1.3, most widgets on) | **28–30 MB**                                  |
| EXE size (v1.3)                               | **~800 KB**                                           |

About 18 MB of the idle RAM is D3D11, Direct2D and the graphics driver before the dock draws anything.
In normal use it grows to roughly 40 MB, see Known limitations.

## Known limitations

- **RAM:** about 30 MB right after start. In normal use it grows: 42 MB after 14 minutes, and once 55 MB (target was under 30 MB). This will be investigated.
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
- The UI is available in German and English only.
- Tested only on Windows 11 with Intel graphics. Windows 10 22H2 is intended but untested.

## Support

GlassDock is free and open source, and it stays that way: no ads, no tracking, no paywall.
If it makes your desktop a little nicer, you can buy me a coffee. It helps me keep fixing bugs and building new features. ☕💙

<a href="https://ko-fi.com/b1njelly"><img height="42" alt="Buy me a coffee on Ko-fi" src="https://ko-fi.com/img/githubbutton_sm.svg"></a>

Not in the mood to spend money? A ⭐ on GitHub helps too.

## License

[MIT](LICENSE). Animation curves adapted from Lucent (MIT), see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

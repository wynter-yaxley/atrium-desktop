<p align="center">
  <img src="assets/atrium-256.png" alt="Atrium Desktop" width="112">
</p>

<h1 align="center">Atrium Desktop</h1>

<p align="center">
  <b>A desktop enhancement suite for Windows</b><br>
  The taskbar, search, window management, control centre and widgets, rebuilt as one.<br>
  It works the way Windows always has, only smoother and better looking.
</p>

<p align="center">
  <a href="https://github.com/wynter-yaxley/atrium-desktop/releases/latest"><b>Download</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#before-you-start"><b>Before you start</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#features"><b>Features</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#getting-started"><b>Getting started</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="docs/FAQ_EN.md"><b>FAQ</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README.md"><b>简体中文</b></a><br>
  <a href="docs/DESIGN_EN.md">Design Guidelines</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="docs/DESIGN.md">设计规范</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="docs/CONTROLS_EN.md">Control Library</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="docs/CONTROLS.md">控件库</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="docs/ICONS_EN.md">Icon Library</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="docs/ICONS.md">图标库</a>
</p>

<p align="center">
  <a href="https://github.com/wynter-yaxley/atrium-desktop/releases/latest"><img src="https://img.shields.io/github/v/release/wynter-yaxley/atrium-desktop?style=flat-square&label=version&labelColor=1d1d1f&color=3a3a3c" alt="version"></a>
  <a href="https://github.com/wynter-yaxley/atrium-desktop/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/wynter-yaxley/atrium-desktop/build.yml?branch=main&style=flat-square&label=build&labelColor=1d1d1f" alt="build"></a>
  <img src="https://img.shields.io/badge/Windows-11-3a3a3c?style=flat-square&labelColor=1d1d1f" alt="Windows 11">
  <a href="LICENSE"><img src="https://img.shields.io/github/license/wynter-yaxley/atrium-desktop?style=flat-square&labelColor=1d1d1f&color=3a3a3c" alt="license"></a>
</p>

<p align="center">
  <img src="docs/images/readme/hero.jpg" alt="Atrium Desktop" width="100%">
</p>

## One desktop

The Windows desktop is several generations of design stacked on top of each other: the taskbar, the tray, the start menu, notifications and quick settings each have their own corners, type sizes and animations. Atrium rebuilds the layer you look at and use every day, and keeps the way you use it.

- **Same habits**: pinning apps, switching windows, right-click menus and dropping a file on an app's icon to open it all work as before.
- **Fewer steps**: search across every drive, window previews, clipboard history, a shelf for files in transit and a volume for each app are all within reach.
- **Only what you want**: the taskbar, menu bar, widgets, Stage Manager and sidebar turn on and off on their own. Use just one if you like.
- **One design language**: the bar, panels, menus and widgets share one glass, and corners, spacing, type and motion follow one set of rules.
- **Multilingual**: 简体中文, English, Русский, Türkçe, or Follow Windows, under System → Language in Settings. Strings live under `locales/`, one JSON file per language; an untranslated key falls back to English.

## Before you start

- **Reversible**: when you quit, Windows' own taskbar comes back. Uninstalling removes the program and its startup entry; your settings and widget layout are kept.
- **System files stay untouched**: unlike other popular customisation tools such as WacOS, TranslucentTB and Seelen UI, Atrium injects no DLLs into the system at all. System files are left as they are, the interface is drawn in windows of its own, and Windows' taskbar is only hidden while it runs. By default it needs no administrator rights and installs no service. Only turning on Enhanced search asks for permission to install [a service you can remove at any time](#atriumindexer-every-file-on-every-drive).
- **Starts with Windows**: on by default; turn it off in Settings.
- **Updates**: checked every 6 hours by default and downloaded in the background. You are told when one is ready and choose when to restart and install it. Turn this off on the About page. If an install fails, the previous version is put back and your settings are kept.
- **Not code-signed**: Windows may block the first run; see [what to do](#if-windows-blocks-it).
- **Maturity**: ready for daily use, with some messaging features still experimental; see [Status](#status).

## Features

- **Find and open**: [Spotlight](#spotlight) · [Start menu](#start-menu) · [Launchpad](#launchpad) · [File Stacks](#file-stacks) · [Sidebar](#sidebar)
- **Manage windows**: [Taskbar](#taskbar) · [Stage Manager](#stage-manager) · [Multiple displays](#multiple-displays)
- **See and control**: [Menu bar](#menu-bar) · [Control centre](#status-ring-and-control-centre) · [Notifications](#notifications) · [Now playing and lyrics](#now-playing-and-lyrics) · [Desktop widgets](#desktop-widgets)
- **Appearance**: [Liquid and frosted](#liquid-and-frosted) · [Icon packs](#icon-packs)

### Spotlight

<p align="center">
  <img src="docs/images/readme/spotlight.jpg" alt="Spotlight searching for 预算 (budget): the top hit a spreadsheet on drive D, then folders on drives D and E and documents from several places; the pointer on a document, a show-in-folder button at the end of its row" width="100%">
</p>

Press Alt + Space (or Ctrl + Space, or no shortcut at all) or click the magnifier on the menu bar, and a field of glass appears near the top of the display under the pointer, as Spotlight does on macOS. Results come as you type, the glass growing down to hold them.

- **Everything in one place**: the results come in sections (top hit, applications, system settings, folders, documents), and a last row carries the same words on to File Explorer's search. Apps, Windows settings and tools come from the same catalog as the start menu, pinyin initials included.
- **Sums and conversions**: type a sum or a unit (`12*(3+4)`, `5 km`, `72 F to C`, `1.5 GB in MB`) and the answer comes first; Enter copies it.
- **Narrowing down**: the three round buttons at the field's end (or Ctrl + 1/2/3, Tab) keep the search to apps, files or settings.
- **Keyboard first**: the arrows pick a row, Enter opens it, Ctrl + Enter shows it in its folder, Esc clears the field and then closes. With the pointer on a row, a button at its end shows the item in File Explorer; anywhere else on the row still opens it.

<p align="center">
  <img src="docs/images/readme/spotlight-answers.jpg" alt="Above, a sum typed in and answered, 2208; below, 5 km turned into 3.10686 miles and 10 里, the picked row copied with Enter" width="100%">
</p>

#### AtriumIndexer: every file on every drive

Out of the box, Spotlight searches your own folders (desktop, documents, downloads and so on). Turn on Enhanced search on the Spotlight page in Settings and, after one administrator prompt, a small background service, `AtriumIndexer`, is installed; from then on every file and folder on every local drive is found by name as you type.

- **Fast**: NTFS drives are read straight from their own file table (`$MFT`, read-only) instead of walking folder after folder, and the USN journal keeps the index current as files are created, deleted and renamed. The index is kept on disk with checksums, so after a restart it picks up where it left off instead of rebuilding.
- **Not only NTFS**: USB sticks and exFAT or FAT drives are walked and then watched for changes. They are indexed when plugged in and dropped from the results when unplugged, and the service never holds up a safe eject.
- **Ranked**: names that start with what you typed come first, your own folders before the system's, and files you recently opened from Spotlight rise to the top, fading back over time (kept per user).
- **Pinyin**: full pinyin and initials both match Chinese names; `ysb` finds 预算表.
- **Precise**: Everything-style terms work too: `ext:pdf` by extension, `size:>10mb` by size, `dm:7d` by date modified, `folder:` / `file:` for only one kind, `-word` to exclude, `*` wildcards, and a term with `\` matches the path.
- **Safe**: the service runs as `LocalSystem` from `%ProgramFiles%\Atrium\Indexer` and answers only on the local named pipe `\\.\pipe\AtriumIndexer`, refusing remote clients. Every query is filtered for the user asking, so other users' personal folders stay out of the results, and Atrium checks that it is really talking to the system service. Turning Enhanced search off in Settings, or uninstalling Atrium, removes the service.

#### Search WSL files

Spotlight includes Windows files and the home folders of running WSL distributions by default, with or without Enhanced search. In the **Files** scope, **All · Windows · WSL** filter chips appear below the search field to narrow the file source; from any scope you can also type `wsl: report ext:pdf` to search only WSL by name and type, or `wsl: /home/alice/projects/` to search by path. Type `wsl:` alone to list available home folders. Press Enter to open a result or Ctrl + Enter to reveal it in File Explorer. Turn off **Search WSL files** under Settings → Spotlight and Atrium stops reading WSL entirely, `wsl:` included. The switch is hidden when WSL is not installed.

Atrium reads the current user's Linux home folders on demand and caches names and metadata in memory for 30 seconds. The next search after that refreshes the list. Distributions need GNU `find` and `realpath`. The scan skips stopped distributions, Docker and Rancher internal distributions, hidden directories, `node_modules`, `__pycache__`, symbolic links and other mounted filesystems. Search terms stay in Atrium and WSL paths stay out of the Windows indexing service.

### Start menu

<p align="center">
  <img src="docs/images/readme/start.jpg" alt="The start menu: search and app tiles above, a capsule with the account, network, volume, battery and power below" width="100%">
</p>

Opened from the Windows logo at the left of the bar, or optionally the Windows key, at the left or in the middle of the screen. The menu is a few separate pieces of glass: a panel with the search box and the app tiles, and below it a capsule shaped like the bar with your account, network, volume, battery, the tray and power; power's choices (shut down, restart, sleep and so on) open in another piece of glass beside it.

- **Tiles**: at first, the apps pinned to the Windows start menu (on Windows 10 with its tile groups). Drag them to another place or another page, or onto another app to make a folder. A folder opens in a small card where it takes a name and gives apps back, and it can be removed from Start together with its apps. The sync button beside the search box brings in what is pinned in Windows and the folders of All apps at any time, and the tiles can be restored to the Windows pins.
- **Size**: drag the grip at the panel's top right corner through four sizes (small, medium, large, huge: `small`/`medium`/`large`/`xlarge`); the pieces of glass spring to the new size. The icon size can be set on its own.
- **Names and icons**: hover a long name to see it in full, rename an app from its right-click menu; an app without an icon shows its initial.
- **Search**: just start typing to search apps, folders, Windows settings, and system tools. No need to click the search box first; an input method's composition shows right in the box, and pinyin initials work too (wx finds 微信). They come from Windows' own lists, with Windows' own names and icons: the Settings pages it opens by a public link, every Control Panel item, every Windows Tools entry, and places such as This PC, Recycle Bin and Downloads; individual switches inside a page are not listed. Search for environment variables, Bluetooth, proxy, firewall, services, Recycle Bin and more, then open the matching page; they can be pinned to Start too. Settings results stay out of All apps, which lists applications A to Z with a letter index to jump through.
- **Right-click**: run an app as administrator, open its file location, or hide an app you do not want to see. The settings can leave the tray or status buttons out of the capsule.

### Launchpad

<p align="center">
  <img src="docs/images/readme/launchpad.jpg" alt="Launchpad: every app, page by page, in one large pane of glass" width="100%">
</p>

A Launchpad entry sits next to the start button. As on macOS, it lists every app, page by page, in one large pane of glass: the apps you installed first, and Windows' own apps in a System apps folder at the end (Settings stays outside). This PC, Recycle Bin, Network and Control Panel are there too.

- Under the search box sits a row of sections: All, Productivity, Development, Internet, Communication, Media & Games and Utilities. Apps are sorted into them automatically; add or rename sections, and drop an app on a section to put it there.
- Portable apps that never show up in the start menu can be added to Launchpad by hand.
- Turn the pages with the wheel, a touchpad swipe, a drag or the arrow keys; they glide on a spring.
- Just start typing to search; the grid narrows with every letter.
- Hold and drag an app to rearrange; a right-click shows the same menu as on the bar.
- Show it as a window or across the whole screen, in the bar's glass or a darker tint.

### File Stacks

<p align="center">
  <img src="docs/images/readme/stacks.jpg" alt="File Stacks: folders fanned out along an arc, each name on a tilted capsule of glass" width="100%">
</p>

Put the folders and files you use most on the bar: a stack entry left of the tray. Click it and they fly out of the entry one after another and fan out along an arc, each name on a capsule of glass tilted with the arc; click one to open it (an Explorer window already on it comes forward), or middle-click for a new window. Prefer things tidy? Show them as a column instead. Add folders in Settings, or pick from common ones such as Downloads and Documents.

### Sidebar

<p align="center">
  <img src="docs/images/readme/sidebar.jpg" alt="The sidebar: a search field, then the clipboard, recent files and the Shelf" width="100%">
</p>

A sheet of glass at one side of the screen for things in transit. Push the pointer against the screen's edge and it slides out, or give it a shortcut; everything in it can be dragged straight out.

- **Clipboard**: the text and pictures you copied recently; click one to copy it again. Keep it in sync with Win + V, or use Atrium's own clipboard, which stays on this PC, remembers files too and has a limit you choose.
- **Recent files**: the same list as File Explorer's Recent. Hover a file to show it in its folder or put it on the Shelf.
- **Shelf**: drop files here, switch windows, and drag them out again. It only remembers where they are; the files themselves are never moved or deleted.

The search field filters all three sections at once, and each section can be turned off.

### Taskbar

<p align="center">
  <img src="docs/images/readme/bar.jpg" alt="The icon under the pointer magnified, with the app's name above it" width="100%">
</p>

- A floating capsule of glass at the bottom of the screen. Icons swell like a wave under the pointer; rest for a moment and the app's name appears.
- Start, Launchpad and Spotlight at the left; File Stacks, the tray, the input method, the status ring, now playing, the clock and notifications at the right, each of which can be turned off in Settings. An app with unread messages carries a red count, and its plate lights up when it needs you.
- Rest on an open app to see a live preview of each of its windows, and switch to or close one from there.
- Right-click an icon for the app's own jump list, as on the Windows taskbar: pinned and recent files, folders and workspaces, and the app's tasks (a browser's new or private window), plus run as administrator and properties. The settings can turn it off for the plain menu.
- Drag pinned apps to reorder them. When the app in front goes full screen or maximised, the bar steps aside (or keep it up, or always hidden). While a game, video or anything else fills the whole screen, the pointer at the bottom edge does not bring the bar up, just like the Windows taskbar, so a full-screen game is never pushed back to the desktop. Optionally, Win + 1…9 open the bar's apps.
- An app's windows share one icon by default; each window can have its own instead.
- Drop a folder on the taskbar to put it in [File Stacks](#file-stacks).
- Turn on the genie effect and a minimized window pours into its icon on the bar, bending as it goes, as on macOS; restored from the bar, it pours back out the same way.

### Stage Manager

<p align="center">
  <img src="docs/images/readme/stage.jpg" alt="Stage Manager: Calendar in the middle, Mail, Photos and Terminal standing in a column at the left; Photos turns to face the pointer and grows a little" width="100%">
</p>

The app you are using stays in the middle of the screen; the others move to one side, their windows standing at an angle in a column, one card per window, even for several windows of one app. Hover one and it turns to face you; click to bring it to the front, or Shift-click to group apps together. When there are more windows than the column holds, scroll the strip and the cards glide on a spring. The side can always show (a window over it moves aside when it comes to the front; a maximized window sends it away until the pointer reaches the screen's edge), or slide out only when the pointer reaches the screen's edge. With “minimize windows to Stage Manager” on, minimizing the app in front sends its window's picture flying into the side instead of down to the taskbar. The Windows Snipping Tool is left out of Stage Manager by default, so its overlay and pause/stop controls stay on screen while recording; add other apps in Settings. Turning Stage Manager off or quitting Atrium puts every window back.

With several displays, each one can have a strip and windows of its own; displays side by side can keep their strips on the outer edges.

<p align="center">
  <img src="docs/images/readme/stage-group.jpg" alt="Notes dragged onto the Mail card, which lights up with a blue outline" width="100%">
</p>

**Drop onto a card to group**: drag a window over a card in the strip and the card lights up with a blue outline; let go and the card's windows fly back to the stage, grouped with it.

<p align="center">
  <img src="docs/images/readme/stage-close.jpg" alt="The pointer on the Calendar card, a close button at its top right" width="100%">
</p>

**Close from the corner**: hover a card and a close button appears at its top right; click it to close that card's windows (apps still ask to save). It can be turned off in Settings.

<p align="center">
  <img src="docs/images/readme/stage-fade.jpg" alt="The first and last cards in the strip blur and fade away" width="100%">
</p>

**Fading ends**: when there are more windows than the strip holds, the first and last cards blur more and more along their own perspective and fade away, so you can tell there is more without a scrollbar; scroll to reach it.

More strip controls:

- **Scrolling**: a vertical or horizontal wheel or touchpad scroll cycles through the whole strip, wrapping at either end. Fine touchpad steps add up to one card; scrolling never brings a window to the front.
- **Add to the current group**: an app's menu on the taskbar has Open / Add to Current Group. With Stage Manager on, its windows join the group, and an app that is not running joins once it opens; with it off, the row just opens the app. Apps left out of Stage Manager do not show the row.

### Multiple displays

Each display can have its own settings for the taskbar, menu bar, sidebar, Stage Manager and widgets: pick a display on the Displays page in Settings, where the preview follows its real proportions.

- Dwell at the bottom edge of another display to summon the taskbar there, or pin it to the primary display, a chosen one, or all of them.
- Taskbar apps can appear on all displays, on the primary display plus the window's own, or only on the window's own.
- When a display is unplugged, whatever was assigned to it moves to the primary display and returns when it is reconnected.

### Menu bar

<p align="center">
  <img src="docs/images/readme/menubar.jpg" alt="A transparent menu bar along the top of the screen: Atrium, Settings, Files and the line being sung at the left; two kept apps, CPU, GPU and memory use, input method, weather, Bluetooth, battery, network, Spotlight, control centre, now playing and clock at the right; the pointer on the weather, the taskbar below" width="100%">
</p>

A menu bar along the top of the screen; turn it on under Menu bar in Settings. Like the system taskbar it keeps its strip of the screen, so maximized windows end below it; it steps aside while a full-screen app is in front and slides back when the pointer reaches the top edge. With several displays the menu bar follows the taskbar: every display the taskbar is on has its own, and a panel opens below the one clicked.

- **Left**: Atrium opens Atrium's settings, Settings opens Windows Settings, Files opens a new File Explorer window.
- **Right**: weather, Bluetooth, battery and network are always there; you choose which of network speed, CPU / GPU / memory, the tray, input method, Spotlight, control centre, now playing and clock join them. Each one opens its own panel: the forecast for the next hours and days, the battery's time left, power draw and health, a minute of network traffic, or a calendar with lunar dates.
- **Lyrics**: the song playing, word by word beside the titles. Move the pointer onto it and it turns into previous, pause and next.
- **Kept apps**: keep the tray apps you use most on the menu bar. Their icons are live, show a red dot when something is waiting, and answer clicks, double clicks and right-clicks exactly as in the tray.

<p align="center">
  <img src="docs/images/readme/menubar-styles.jpg" alt="The menu bar's three styles, top to bottom: light, dark and transparent" width="100%">
</p>

Four styles: **light** and **dark** use Windows' own acrylic; **transparent** has no backing, and its text turns dark over light parts of the desktop and white over dark ones, region by region; **follow system** switches with Windows' light and dark mode.

<p align="center">
  <img src="docs/images/readme/system.jpg" alt="Four panels opened from the menu bar: system use, network speed, battery and weather" width="100%">
</p>

CPU, GPU and memory open the system panel: how much is in use, the last minute's trend, and the apps using the most.

### Status ring and control centre

<p align="center">
  <img src="docs/images/readme/ring.jpg" alt="The status ring: charging, adjusting the volume, adjusting the brightness" width="100%">
</p>

Instead of a row of battery, network and volume icons, the right of the bar has a single ring. The outer ring is the battery, with a bolt in its gap while charging; the centre is Wi‑Fi. When you change the volume or brightness, the ring turns into that level and goes back to battery and Wi‑Fi 1.5 seconds later. Scroll over the ring to change the volume. If you prefer the Windows look, switch to network, volume and battery icons side by side.

<p align="center">
  <img src="docs/images/readme/control-center.jpg" alt="The control centre: Wi‑Fi and Bluetooth at the top left, battery and casting at the top right; below them two rows of modules arranged by hand: a Stage Manager tile with round Dark mode and Do Not Disturb buttons, then round Settings and Screenshot buttons with a Hide desktop icons tile, the ones turned on lit whole; then display brightness and sound, each its own piece of glass" width="100%">
</p>

Click the ring for the control centre: Wi‑Fi, Bluetooth, battery, casting, Stage Manager, display brightness, sound and output device, and a volume for each app. Expand a Wi‑Fi network inline to enter a password and connect, or disconnect and forget saved networks (enterprise login networks hand off to Windows); connect or disconnect headphones and speakers right in Bluetooth; adjust brightness per monitor across multiple displays (via DDC/CI for external monitors, noting any unsupported ones). Do Not Disturb, dark mode, energy saver, mobile hotspot, airplane mode, VPN, live captions, the camera's studio effects, Hide Desktop Icons, plus Screenshot, Screen Recording, Calculator and Settings shortcuts can be arranged row by row in Settings — pick a layout per row (full width, two tiles, one tile plus two round buttons, or four round buttons) and choose a module for each slot. Click the clock for a calendar with the Chinese lunar calendar and holidays.

### Notifications

<p align="center">
  <img src="docs/images/readme/notifications.jpg" alt="The notification list: three cards, and below them a capsule with the count, Collapse and Clear all" width="100%">
</p>

Click the bell for notifications: new ones stack up, and a click lays the stack out as a list. Hover a card and a close button appears at its top right.

Under Notifications → Notification position in Settings, choose Follow taskbar (default) or any of the primary screen's four corners (top left, top right, bottom left, bottom right); in corner mode, new notifications slide in from the screen edge, existing ones shift smoothly to make room, long lists scroll, and the notification centre opens in that corner.

<p align="center">
  <img src="docs/images/readme/buoy.jpg" alt="With the taskbar hidden, app icons rise like buoys from a thin sea at the screen's bottom edge" width="100%">
</p>

Messages still reach you while the taskbar is hidden: with Buoy notification on, the icon of an app with something new rises from a thin sea at the screen's edge, and a click opens the app. It can stay away during games.

### Now playing and lyrics

<p align="center">
  <img src="docs/images/readme/now-playing.jpg" alt="Now playing: the bars on the taskbar and the player card" width="100%">
</p>

While a music or video app plays, five bars appear to the right of the status ring and move with the sound. Click them for a card with the album art, title and artist, a progress bar you can drag, previous, play/pause and next, plus like and lyrics. Scroll over the bars to change the player's volume. NetEase Cloud Music, QQ Music, Spotify and Apple Music are supported; what each one allows differs with its interface, and Settings spells it out. You can also show only chosen apps, or leave some out.

<p align="center">
  <img src="docs/images/readme/lyrics.jpg" alt="Desktop lyrics: words light up as they are sung, in colours from the album art, with a translation below" width="100%">
</p>

**Desktop lyrics**: words light up as they are sung, in colours taken from the album art, with a translation if you like and a choice of sans or serif type. Locked, clicks go through them; unlocked, drag them anywhere.

<p align="center">
  <img src="docs/images/readme/lyrics-skyline.jpg" alt="Skyline lyrics in immersive mode: the current line centred at the bottom of the screen, its words drifting out to both sides and blurring, above a light that follows the music" width="100%">
</p>

**Skyline and immersive mode**: with the Skyline effect, words that have been sung spread to both sides and fade with distance. Turn on immersive mode and the taskbar makes way while music plays, leaving only the lyrics and a light that follows the sound; when the music stops, the taskbar returns.

<p align="center">
  <img src="docs/images/readme/menubar-lyrics.jpg" alt="Lyrics on the menu bar; under the pointer they turn into previous, pause and next" width="100%">
</p>

**Menu bar lyrics**: lyrics can sit on the [menu bar](#menu-bar) too, where the pointer turns them into the player's keys.

To find lyrics, the song's title and artist are sent to NetEase Cloud Music, Kugou and LRCLIB; nothing is sent while lyrics are off.

### Desktop widgets

<p align="center">
  <img src="docs/images/readme/widgets.jpg" alt="Widgets on the desktop" width="100%">
</p>

Fifteen kinds in a range of sizes: clock, digital clock, calendar (with the lunar calendar), weather, weather and calendar, battery, Bluetooth devices, network, system monitor, notes, reminders, photos and music, plus desktop files and desktop apps, which gather the desktop's icons into a box. The medium clock and digital clock show the time in a few cities; right-click and choose 更改城市… (Change city) to swap any of them. They snap to a grid wherever you drop them; hover one and an arc appears at its lower corner, drag it to resize. Widgets sit below all windows and come to the top when you press Win + D.

With several displays, each display has widgets of its own: a display seen for the first time starts with a copy of the main display's widgets (contents included), and from then on each set is its own. Drag a widget to another display and it belongs there; a display that is unplugged keeps its widgets, and they come back with it. Settings can put them back on a single display.

<p align="center">
  <img src="docs/images/readme/widget-materials.jpg" alt="The widgets' three materials: like the taskbar, dusk and colour" width="100%">
</p>

Three materials: the clear glass **like the taskbar**; **dusk**, the same glass dimmed with all-white text; and **colour**, opaque faces in their own colours.

### Liquid and frosted

<p align="center">
  <img src="docs/images/readme/material.jpg" alt="Liquid on the left, frosted on the right" width="100%">
</p>

The glass bends what is behind it, with a touch of highlight and dispersion at the edge. Liquid (left) is the clearer one, frosted (right) the calmer one; transparency, blur and refraction can be tuned in the settings. Text on the glass switches between dark and light with the brightness behind it.

**Each surface on its own**: on the Material page in Settings, the taskbar, start menu, Launchpad, Spotlight and desktop widgets each have a "Use the global material" switch. Turn it off and that surface gets a material of its own: preset, transparency, blur, refraction, edge, dispersion, highlight, shadow and tint, starting from the global one, with the preview showing that surface. A clear liquid taskbar with a calmer frosted Launchpad and widgets, for instance. The popups (notifications, control centre, tray, calendar and menus) always use the global material.

### Icon packs

Bring your own icons: import a `.zip` icon pack or a folder of pictures named after your apps, and the app icons on the taskbar, in the start menu, in Launchpad and in Spotlight change together; kept apps on the menu bar, the source app icon on notification cards and the small app icons in the control centre's sound page (per-app volume) can come from the pack too; the taskbar's own entries (start, Launchpad, Spotlight, tray, notifications, file stacks) can be replaced the same way. The "App icons" page in Settings previews, switches and removes the active pack, and returns to Windows' icons at any time. A pack may describe each app and entry in its `pack.json`, or name its pictures after the apps and need no manifest at all; entries drawn live, file and folder icons, tray icons, Atrium's own notification icon and album artwork are not affected. See [docs/ICON-PACKS.md](docs/ICON-PACKS.md).

## Getting started

1. Download `Atrium-<version>-win-x64.zip` from [Releases](https://github.com/wynter-yaxley/atrium-desktop/releases/latest) and unzip it anywhere.
2. Run `Atrium.exe`. The glass taskbar appears at the bottom of the screen; on first run it imports the apps pinned to the Windows taskbar.
3. Double-click Atrium's tray icon, or right-click it and choose 外观设置… (Appearance settings…), to open the settings: material, size, pinned apps, notifications, widgets and the four modules' switches. Check for updates on the 关于 (About) page.
4. Right-click the tray icon and choose 退出 Atrium (Quit Atrium) to exit completely. Settings are kept in `%LOCALAPPDATA%\Atrium`. If you turned on Enhanced search in Spotlight, the optional `AtriumIndexer` service runs as `LocalSystem` from `%ProgramFiles%\Atrium\Indexer` and answers local queries over `\\.\pipe\AtriumIndexer`; you can turn it off in Settings or remove it during uninstall.

> Upgrading from `v2.7.0` or earlier with custom files inside the install folder? Extract the new release to a fresh empty folder first — see [docs/UPGRADE-MIGRATION.md](docs/UPGRADE-MIGRATION.md).

Requirements: Windows 10 19041 or later; Windows 11 recommended.

### If Windows blocks it

Atrium's releases are not code-signed, so each new version's files have no reputation with Windows yet.

- **SmartScreen says "Windows protected your PC"**: choose *More info* › *Run anyway*.
- **"An Application Control policy has blocked this file"** (when starting Atrium, or as "更新未安装", update not installed): Smart App Control or an organisation's App Control policy refused the new files. An update puts the previous version back, and your settings are kept. Run `(Get-MpComputerStatus).SmartAppControlState` in PowerShell:
  - If it says `On`: you can turn it off under Windows Security › App & browser control › Smart App Control. On some Windows versions it cannot be turned back on without reinstalling Windows.
  - If it says `Off` and Atrium is still blocked: an organisation's policy is the likely cause. Ask the administrator to allow Atrium's folder.

## Status

- **Ready for daily use**: taskbar, menu bar, start menu, Launchpad, Spotlight, File Stacks, Now playing, lyrics, sidebar, control centre, calendar, tray, notifications, desktop widgets, Stage Manager, settings.
- **Experimental**: Windows notifications shown as Atrium cards; WeChat and Feishu messages; reading WeChat 4.x's local database.
- **Known limits**: recorders and remote-control apps that use DXGI desktop duplication (UU Remote, ToDesk, Sunlogin) may miss Atrium. Under System, Remote control compatibility defaults to Auto for RustDesk (requires tray hosting and a visible icon) and UU Remote (window indicators). Choose Always enabled for recording or if detection fails. The glass shows the wallpaper while compatibility is active. On laptops with two GPUs, Atrium needs one restart after its first run.

## Building

Needs the .NET 10 SDK and Visual Studio or the Build Tools with the C++ workload and the Windows SDK (CMake 3.25+).

```powershell
./tools/build.ps1          # writes dist/Atrium; add -Zip for a package too
```

The core is C++20 (Win32, Direct3D 11, DirectComposition); the settings app is WinUI 3.

## Design

Every surface shares one design language, and every value has one source:

- **Design guidelines**: [docs/DESIGN_EN.md](docs/DESIGN_EN.md). Grid, type, colour, material, layers, shape, icons, motion, states and the rules for each component.
- **Control library**: [docs/CONTROLS_EN.md](docs/CONTROLS_EN.md). The structure, sizes and states of each control; the native interface and the settings app implement the same definitions.
- **Icon library**: [docs/ICONS_EN.md](docs/ICONS_EN.md). How icons are drawn: grid and keylines, stroke, colour, names, and the table that gives each meaning one icon; the masters are SVGs maintained by Atrium in [assets/icons](assets/icons), with no icon fonts.
- **Design tokens**: [docs/design-tokens.json](docs/design-tokens.json). The constants of both the native core and the settings app are generated from it.

The Design language page in the settings app shows these rules live.

<p align="center"><img src="docs/images/icons.svg" alt="Atrium's icons" width="720"></p>

## Contributing

Design feedback, and reports from other hardware and Windows versions, help the most. See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

[MIT](LICENSE). Visually inspired by Apple's Liquid Glass; this project is not affiliated with Apple or Microsoft.

<sub>The pictures on this page are rendered offline at Atrium's real sizes and material settings; the app icons are original illustrations, and the lyrics, files and notifications are made up.</sub>

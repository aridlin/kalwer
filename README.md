# Kalwer

A resident native GTK3/Cairo frontend for Elephant, visually paired with
Workspace Field. The complete launcher is rendered to an offscreen ARGB
surface first, uploaded only when its content changes, then exposed through a
GPU fragment-shader halftone coverage mask.
The circles in the mask never carry colors of their own: every visible pixel
comes from the finished launcher below it.

![Kalwer app search revealing through its GPU halftone mask](screenshots/search.png)

![Kalwer interactive command popup](screenshots/terminal.png)

## Features

- Native Unicode lookup (`+200b`, `+zero`), emoticon search (`/wemote`), and SSH host search (`/wssh`).
- On Linux and Windows, `/delaypress enter 20s` sends a key to the focused app after a delay. Use `/delaypress mouse1 5s` to click at the pointer position. Mouse buttons 1 through 5 are left, right, middle, back and forward. `/manualpaste` types clipboard text after three seconds. Esc cancels the countdown. KDE Wayland uses the session shortcut service and `/dev/uinput`. X11 uses XTest. Windows uses ordinary foreground input and cannot send keys to a higher-privilege app.
- `/categories` manages app groups on Linux, Windows and Android.
- On first launch, Linux and Windows ask whether to start Kalwer at sign-in. Change the choice later in `/config`.
- `/ytdownload [URL]` opens Kalwer’s native download picker on Linux, Windows and Android. Choose a resolution up to 1080p or select MP3. Defaults to the ProLiant at `https://prol.aridlin.pl/ytdownload/`. Change the endpoint with `/ytdownload-server <HTTPS URL>`. [Server setup](services/ytdownload/README.md)
- Linux `/file [path]`: opens Downloads in Kalwer’s terminal popup with a thumbnail browser sorted by modification date (newest first; Downloads mixes files and folders), file previews, drag/copy attachments, and saved folder bookmarks. Enter opens a selection; Ctrl+C copies a selected file without opening it; Escape or × returns from preview. Typing searches filenames; Ctrl+F focuses search and Ctrl+L edits the path. Popup backgrounds use the configured opacity and cached halftone/dither transparency masks, keeping labels and thumbnails sharp. Tiles are built incrementally and visible thumbnails load with at most two concurrent jobs. Images and cached desktop thumbnails are shown; text previews show the first 64 KiB.
- System-wide `:` file search through Everything on Windows and plocate on Linux.
- GPU-backed, animated halftone coverage over the fully rendered interface.
- Scrollable Elephant application search with persistent, unlimited favourites
  grouped above normally ranked results.
- Interactive Zsh command sessions, background jobs, completion notifications,
  output copying, and live handoff to Ghostty.
- Firefox Google search mode and a native precedence-aware calculator.
- Warm resident process with three-second query and selection restoration.
- GitHub release updates on Linux and Windows with a post-update banner.
- Nine desktop popup games, a permanent koin wallet, and optional minigame unlocks.

## Build and run

```sh
make
./elephant-field
./elephant-field --daemon
```

The resident process owns `pl.aridlin.ElephantField`; activating that
application ID toggles the window without constructing a new GTK process.

## Controls

- Type to search Elephant's `desktopapplications` provider.
- Up/Down or Ctrl+P/Ctrl+N moves the selection.
- Left/Right, Home/End, Shift-selection, and Ctrl+A/C/X/V edit the search text.
- Enter launches the selected result.
- Alt+Enter toggles a favourite and moves it into the pinned group.
- Shift+Enter inserts a newline in the launcher input. The search box grows up
  to eight lines, then scrolls; selection, clipboard, undo and arrow-key editing
  use native controls. Enter submits, and Ctrl+Up/Down selects results while
  editing multiple lines. Multiline paste preserves line breaks. In a running
  PTY, Shift+Enter opens an input area inside the same popup; Enter sends it and
  Escape keeps the session draft.
- Escape closes the launcher.
- Mouse hover and click work on result rows.
- Five on-screen rows are interactive. Mouse wheel, arrows, and Page Up/Down
  scroll later results into those selectable positions; the lower rows are a
  non-interactive halftone preview.
- `+200c` finds U+200C ZERO WIDTH NON-JOINER; `+200b` finds ZERO WIDTH SPACE.
  `+zero` lists all matching Unicode names (case insensitive). `+fe` shows the
  exact U+00FE first and then all name matches; use `+U+FE` for only the exact
  code point. Results preview the actual glyph, with a space marker for invisible
  characters and a dotted circle for combining marks. Enter copies the
  selected character, including invisible characters. Hexadecimal code points
  accept `+1f600`, `+U+1F600` and `+0x1f600`. Names use bundled Unicode 16.0 data;
  lookup is offline. NUL and surrogate code points are not offered for copying.
- `/wemote` lists built-in text emoticons and kaomoji directly in the launcher.
  `/wemote shrug` filters by face, name, category or tags. Enter copies the face.
- `/wssh` lists concrete aliases from `~/.ssh/config`; `/wssh server` filters them.
  Include files and `*`/`?` Include globs are supported (bounded to 128 files and
  16 levels). Alias names use letters, numbers, dots, underscores and hyphens;
  wildcard Host patterns are not selectable. Enter starts `ssh ALIAS` in the
  terminal popup. OpenSSH handles keys, usernames, proxy commands and other
  connection settings. No private SSH configuration is bundled with Kalwer.
- `> command` runs immediately in an interactive VTE popup. Tab and Shift+Tab
  cycle Zsh-resolved command/path completions.
- Command popups can copy output, continue the same tmux session in Ghostty, or
  detach into the background. The matching shortcuts are Ctrl+Shift+C/G/B.
- `<` lists running background commands; selecting one reattaches its live popup.
- `/malcip` hides Kalwer and toggles the installed MALCIP cinematic overlay.
- Background completion sends a success or failure desktop notification based
  on the process exit code.
- `? search` opens Google in Firefox after switching to the most recently used
  Firefox workspace.
- Arithmetic is evaluated locally with normal precedence, parentheses, powers,
  percent-of, `sqrt(...)`, and `√`. Both `.` and `,` work as decimal separators, including standalone inputs
  such as `1.5` and `1,5` (both offer `3/2`). Decimal is the first result, followed by
  reduced fraction, mixed-number, and percentage forms when applicable.
- Reopening Kalwer within three seconds restores the exact query, result
  selection, and scroll position.
- `/settings` opens persistent controls for prompt retention, the PTY connector
  and vertical-expansion durations, and the finished-command auto-close delay.
- `/exit` closes the resident Kalwer process cleanly.

![Kalwer calculator decimal, fraction, mixed-number and percentage results](screenshots/calculator.png)

GTK/Cairo remains responsible for font shaping, themed icons, and the finished
UI texture. `GtkGLArea` handles the per-frame ordered dot-density field,
radius falloff, selection outline, alpha compositing, and opening reveal.

The backend request is run asynchronously as
`elephant query --json --async=false`, and activation is delegated back to
Elephant with the result's provider, identifier, and first/default action.

## Installation

The [latest GitHub release](https://github.com/aridlin/kalwer/releases/latest)
includes both `kalwer-linux-x86_64` and `kalwer.exe`. The Linux build is the
normal optimized, unstripped executable and uses the GTK3/VTE runtime libraries
listed below.

On Arch Linux, install `kalwer` from the AUR. For a source build, install a C++20
compiler plus GTK3, JSON-GLib, libepoxy, VTE3, libcurl, GStreamer (app/video development libraries), pkgconf, and make. Install
`gtk-layer-shell` (development package on distributions that split headers)
before building to enable native Wayland popup placement. Then run:

```sh
make
sudo make PREFIX=/usr install
sudo install -Dm644 kalwer.service /usr/lib/systemd/user/kalwer.service
systemctl --user enable --now kalwer.service
```

The standalone Linux build uses `curl` as its background HTTPS update transport;
package-managed installs in non-writable system directories are left to their
package manager. Optional runtime integrations are Elephant, tmux, libnotify,
Firefox, Ghostty, and Hyprland. A typical resident activation binding is:

```ini
bindd = $mainMod, E, App launcher, exec, /usr/bin/gdbus call --session --dest pl.aridlin.ElephantField --object-path /pl/aridlin/ElephantField --method org.gtk.Application.Activate '{}'
windowrule = border_size 0, match:class elephant-field
windowrule = no_shadow on, match:class elephant-field
```

Kalwer is released under the MIT License.

## Android preview

The native [Android port](android/README.md) opens as a fullscreen translucent
launcher, ready for a side-button **Open app** binding. It searches installed apps,
keeps favourites, calculates locally, and defaults to Google on Enter when no
local results match. `>` provides phone actions in place of the desktop PTY.
Android also supports `:` file search within a selected folder, `?` for web search,
`*` for Notes, appearance presets, and WAD and Kar artwork imports through the
Android document picker. See the [Android build instructions](android/README.md).

## Windows prototype

The native Windows target lives in `windows/`. It uses Win32 for its resident
single-instance process and global `Alt+Space` binding, Direct2D/DirectWrite to
render the complete launcher, and Direct3D 11 plus DirectComposition to apply
the same GPU halftone coverage mask to that finished interface.

Cross-compile it from Linux with MinGW-w64:

```sh
cmake -S windows -B build-windows -G Ninja \
  -DCMAKE_SYSTEM_NAME=Windows \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows
```

Run `kalwer.exe` once to keep it resident. `Alt+Space` toggles it; a
second invocation also toggles the existing instance. This early port already
supports Start Menu application discovery, fuzzy search, native edit/selection
keys and clipboard shortcuts, scrolling, persistent Alt+Enter favourites,
multi-form calculator queries, and `?` Google queries. `>` runs commands
directly in an embedded interactive ConPTY session: output streams into the
animated side panel, keyboard input is forwarded to the process, output can be
selected/copied, and completed commands retain their real exit code. `BG`
detaches a live command; `<` lists background commands and reopens their panel,
with a success/failure notification on completion. `/settings` adds the shared
timing/retention controls plus a current-user autostart toggle; it writes only
the `HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run` `Kalwer` value and
never requires administrator access. `/exit` terminates the resident instance.
Update checks run off the input/render thread. A newer `kalwer.exe` is staged
beside the running executable and applied automatically once commands finish and
the launcher is hidden; Kalwer relaunches itself. Both platform updaters require the matching release SHA-256 file
and validate the executable format before installation; a failed or incomplete
download leaves the current build intact.

### Antivirus reports

Windows builds are currently unsigned. Version information identifies the product,
but is not an Authenticode signature or a promise of antivirus acceptance.
If Defender blocks a download, leave protection enabled and do not add an exclusion.
Record the exact threat name, release, file SHA-256 and Defender intelligence version.
An on-demand scan on another machine or VirusTotal is not a guarantee that a
download/cloud or runtime check will agree. Suspected false positives should be
[submitted to Microsoft as a software developer](https://www.microsoft.com/en-us/wdsi/filesubmission).

The manual `Windows release Defender scan` GitHub workflow checks exact released
executables against updated Defender intelligence and logs their hashes. A missing
scanner or failed scan is an error, never a pass. It does not change exclusions or
disable protection. Disposable CI runners explicitly enable real-time and cloud
protection, allow safe sample submission to Microsoft, verify cloud connectivity,
and mark samples as Internet downloads. No sample is executed. This still does not
reproduce a particular browser or runtime behavior. The default local on-demand check
does not change these protection settings and can be run on Windows with
`./windows/scan-release.ps1 -ReleaseTag v0.5.1` from an administrator PowerShell.
Since v0.5.1, Kalwer no longer bundles or extracts the Everything installer;
`/index-setup` opens the vendor's download page. This reduces unnecessary executable
bundling, but does not establish the cause of historical detections.

## System-wide file search (Linux and Windows)

Type `:report` or `:projects invoice` to search files and folders across the system. Enter opens the selected result. Names and paths are searched, not file contents. Results prefer exact filenames, then name prefixes/substrings, then path matches. Up to 512 results are shown; narrow broad searches to find a specific file. A bare `:` shows index status. `/index` explains the active backend and `/reindex` requests a refresh.

**Windows uses [Everything](https://www.voidtools.com/)** through the official SDK's Unicode IPC protocol. Queries run off the UI thread with cancellation and bounded waits. An existing running Everything instance is reused; an installed instance is started in the background when needed. If Everything is missing, run `/index-setup`: its official download page opens in your browser. Install it normally and keep its service enabled. Kalwer does not embed or extract its installer. It indexes NTFS/ReFS volumes and maintains live changes; configure Everything's folder indexing for other filesystems and network shares. SDK license provenance is in [`vendor/everything`](vendor/everything/README.md).

**Linux uses [plocate](https://plocate.sesse.net/)**. The first query starts an incremental `updatedb` scan of `/` as your normal user, including home subvolumes and mounted local drives. The old system database can supply initial results while the private index builds. Virtual/network filesystems and `.snapshots` are excluded. Permission-protected directories remain inaccessible. The private database lives in `$XDG_CACHE_HOME/kalwer/system.plocate` (normally `~/.cache/kalwer`) with owner-only access. Refreshes run every 15 minutes while Kalwer is running and reuse unchanged directory metadata. `/index-setup` installs plocate through your distribution's package manager if needed; `/reindex` then starts indexing. Quotes group Linux search terms, and standard locate wildcards are supported.

The former SQLite directory crawler is no longer linked or used. Its old `files-v2.sqlite` database and `file-roots.txt` setting are ignored; they may be removed with Kalwer stopped. No existing Everything configuration or system locate database is overwritten.

Regression checks:

```sh
g++ -O2 -std=c++20 -pthread tests/system_file_index_test.cpp -o /tmp/kalwer-system-index-test
/tmp/kalwer-system-index-test
```

## Bluetooth devices (Linux)

Open `/bluetooth` or `/bt` to manage devices through BlueZ. The panel lists
connected devices first and shows battery levels when available. Choose an
adapter if you have several. Select **Scan** to look for nearby devices for
30 seconds. **Stop scan** or closing the panel releases Kalwer's scan.

Type part of a name or address to filter the list. Use Down to move into the
list and Enter to pair, connect or disconnect the selected device. Complete
pairing prompts in your desktop's Bluetooth agent (for example, Blueman).
**Trust** and **Untrust** change the device's trust setting. **Forget** requires
a second click to remove the pairing. Esc cancels that confirmation or closes
the panel.

The panel needs the system Bluetooth service and a running pairing agent for
new pairings. It uses GIO on the system bus. Run `tests/run_bluetooth.sh` with
Xvfb and dbus-run-session installed to test against an isolated mock service.

## Commands, completion and reusable popups

Type `/` for the command list. `/help` opens scrollable help in the animated
right-side popup; `/about` opens information. `/files`, `/apps`, `/web`, `/terminal`
and `/jobs` switch modes. `/reindex` requests a background refresh. `/settings`
and `/exit` remain available. Up/Down chooses a command; Enter runs it.

Gray inline ghost text previews a matching slash command, application name or
file-name prefix when the caret is at the end. Tab accepts the suggestion.
Suggestions do not alter the input until accepted. Linux's existing `>` shell
completion continues to handle command arguments.

Both hosts expose `open_popup(kalwer::PopupDocument{title, body})` for plain text,
using the same animated frame and copy/close interactions as terminal output.
Text popups do not create a shell or background job, do not auto-close, and
support selection, copying and scrolling. Terminal-specific buttons appear only
for terminal sessions. The shared `launcher_commands.hpp` catalog generates help.
Linux terminal and text popups eject from the right edge of the search bar,
unfold beside the launcher, and stay there. Game popups use the same line and
unfold animation, then ease into the monitor’s upper-right corner over 420 ms.
Placement is clamped to the monitor work area. X11/XWayland follows the actual
launcher position; native Wayland uses gtk-layer-shell when available and the
launcher’s requested centered position, since Wayland does not expose absolute
coordinates for regular windows. No KWin placement rule is needed.

The `Kalwer Command Output` title is retained. Remove old compositor rules that
force its position; those rules can override Kalwer’s own animation.

Android caches installed-app components and labels on disk as well as in memory.
Cold launches display the saved catalog before PackageManager discovery completes;
package and locale changes trigger background refreshes. Icon loading uses a
separate queue. Corrupt or wrong-language snapshots fall back to discovery, and
failed refreshes preserve a usable cached list.

## Automatic updates and the update banner

Updates download, verify and install automatically. There is no install-confirmation
prompt. Once the new version is running, a small `Updated to v…` box appears above
the search field on the first three launcher openings. The count persists across
restarts; a fresh installation does not show an update banner.

`/updates` shows the running version and latest update status, including failures
and package-manager-owned installations. Linux replaces the verified executable
on disk; Windows stages the verified executable. Both activate the update and
relaunch automatically once the launcher is hidden and active commands finish,
including background commands and administrator PTYs. No manual restart is needed.
Checks run at startup, hourly, and when /updates is opened. On desktop, explicitly
opening `/updates` also checks newer prereleases. Background checks retain the
stable channel. Both the binary and checksum must be available before a release
is selected; older versions and drafts are skipped. A pending update does not
lose the manual prerelease request. Android uses the system APK installer.

### Run with elevated privileges

Press **Ctrl+Enter** on an app or `> command`. On Linux, enter your sudo password in the popup just above the search bar. The command runs in the background. Type `<` to find a running job and reopen its terminal. Shell pipelines and redirections run inside the elevated shell. GUI apps remain subject to their own root and display-session restrictions. Windows uses the standard UAC prompt: apps use Run as administrator, and commands open a dedicated elevated Kalwer PTY window with the same right-side animation. Closing that window ends its elevated session; backgrounding is unavailable there. Packaged Windows apps that cannot run elevated show an explanation. Normal Enter keeps its usual behavior.

This release is delivered by the automatic updater, with the existing three-opening update banner.

`/updates` performs a fresh background check and updates its popup live. Resident desktop launchers also recheck hourly. Concurrent requests share the active check, preventing duplicate downloads.

On Windows, Alt+Space closes an open popup even while another app has focus (same action as its × button, stopping an active command). Clicking Kalwer restores keyboard input so Escape works again.

Popup dismissal reverses its opening timeline: the full contents compress vertically into the horizontal line, which retracts before the launcher fades away from the results toward the search bar. Text is transformed rather than rewrapped into a smaller layout. This also applies to help and other text popups.

## Native popup games (v0.6.0)

Type `/snake`, `/minesweeper`, or `/peggle` and press Enter. The launcher hides
and the animated command-output popup moves to the top right and stays open until you explicitly close it with
Escape or the popup close button. These are custom C++ games drawn with Cairo
on Linux and Direct2D on Windows; no terminal, browser, or external game is launched.

- **Snake:** arrows or WASD to steer, Space to start. Eat the orange food and avoid walls and your body.
- **Minesweeper:** reveal with a left click; flag with a right click. Arrows/WASD move the cursor, Space/Enter reveal, and F flags. Find 10 mines on a 9×9 board; the first reveal and its neighbors are safe.
- **Peggle:** an original peg-and-ball implementation with custom drawn graphics. Aim with the mouse or left/right arrows, then click the board or press Space/Enter to shoot. Clear all orange pegs with 10 balls. Catch a ball in the moving bucket to earn it back.

Press R or click Restart for a new round. Gameplay, elapsed time, balls, and the
bucket stop immediately when the game loses focus, then resume without catching
up missed time. Losing focus and finishing a round never close the popup. The
launcher shortcut brings the existing game back into focus. Automatic updates
can download in the background but wait until the game is closed to restart.
Desktop release assets and their SHA-256 files deliver these games through the
existing automatic updater. Android is unchanged.

Game-rule and focus-pause tests run on Linux and Windows in the Native games
workflow. Locally: `g++ -std=c++20 tests/games_test.cpp -o /tmp/games-test && /tmp/games-test`.

## Peggle, koins, and appearance (v0.7.0)

Peggle now has four rotating boards (Orbit, Cascade, Bloom, Fortress), round pegs
and angled capsule bricks, fixed-step collision solving, and a curved trajectory
preview using the same physics as the ball. Mouse/arrow aiming spans ±85°; Q/E
make fine adjustments. Green `+` pegs blast nearby targets, cyan ring pegs extend
the guide for three shots, green bucket pegs widen the catch for three shots,
and purple bonus pegs score extra. Orange-clear multipliers rise through
1×/2×/3×/5×/10×; a shot's combo increases every five hits up to 5×. A shot earns
free balls at 2,500, 7,500, and 15,000 points, plus one for a bucket catch. Hit
pulses, sparks, score labels, a short ball trail, and a recoiling launcher add
motion. All gameplay and effects pause when the popup is unfocused.

Wins award **koins** once per round: Minesweeper 30, a fully cleared Snake board
75, and Peggle 50 plus 5 per remaining ball. `/koins` shows the permanent device
wallet and win count. The balance appears in game and shop popup titles, never
in the search bar. `/shop` spends koins on optional unlocks. Resetting a game or loading a config
does not reset the wallet. Linux stores it in `$XDG_STATE_HOME/kalwer/koins-v1`
(normally `~/.local/state/kalwer/koins-v1`); Windows stores it in Kalwer's local
application data directory. No account or cross-device synchronization is used.

`/settings` (also `/config`) offers:

- Halftone (default), Atkinson, Floyd–Steinberg, Bayer 4×4, Bayer 8×8, Threshold.
- Forest, Amber, Glacier, Rose, Violet, Mono, and Signal Geometry color themes.
- Surface opacity (30–95%) and dither dot size (1–8, default 1).
- Independent launcher and popup dither selections, each with a Keep Halftone checkbox.
- Black-and-white backdrop checkbox. Threshold always uses pure black and white.

Signal Geometry uses a stepped search frame, divided result rows, a red selection rail, and square-edged popups.

`/config-save` writes the current appearance preset; `/config-load` restores it.
These are editable `appearance.ini` and `preset.ini` files in Kalwer's config
folder. Wallet data is deliberately separate from presets. Halftone transparency
is applied to all five games without softening their text or game pieces.
The game popup has a defined border and a dark, subtly dithered translucent title.

Other dither modes process the actual **live underlying app windows** on
Hyprland, captured with its toplevel export protocol and composited in stacking
order, excluding Kalwer itself. Updates run off the UI thread at up to roughly
6 Hz. The capture worker only supplies raw frames; OpenGL 4.3 compute on Linux
and Direct3D 11 compute on Windows perform dithering at native resolution (Linux
supersamples for fractional display scaling). Atkinson and Floyd–Steinberg use
dependency-ordered error diffusion, not tiled approximations. Frames are immutable
and uploaded only when changed; rounded stipples are composed by the GPU.
Desktop wallpaper/layer surfaces outside app windows are not exported;
those regions use a neutral backdrop. Other Wayland compositors retain normal
transparency when this optional protocol is unavailable. Windows uses live
capture with Kalwer excluded (Windows 10 2004+); a failed exclusion prevents
capture to avoid visual feedback. This also excludes Kalwer from other screen
captures while a live dither mode is selected. Captured pixels stay in memory;
there are no screenshots written to disk or sent over a network.

The Linux game, popup title and border share one GPU canvas with a reusable glyph atlas.
Peggle caches its aim preview until the aim or board changes; collision checks
reject distant pegs before expensive capsule math. Rendering is capped near 60 Hz
for animated games and stops while unfocused. Static Minesweeper redraws on input
and timer changes. Windows uses Direct2D and cached text formats.

On Hyprland, compositor-wide opacity may otherwise make even controls transparent.
A popup-only rule can keep application alpha authoritative:
```ini
windowrule = opacity 1.0 override 1.0 override, match:title ^Kalwer Command Output$
windowrule = no_blur on, match:title ^Kalwer Command Output$
```
Third-party protocol notices are in `THIRD_PARTY_NOTICES.txt`.

Android v0.3.0 applies the themes, dither selection, and opacity throughout the
app. It uses a one-frame backdrop snapshot through Android's screen-sharing
consent flow, processes it with a GLES 3.1 compute shader, then stops capture.
No dither pixel loop runs on the Android UI thread. Devices without a compatible
compute context retain transparency. Refresh it in settings; choosing
Halftone needs no screen capture. Android settings can export/import a bounded
JSON configuration through the system file picker. Android currently has no
mini-games; its device wallet remains available for future features.


## Garden Defense, chess and the koin shop (v0.8.0)

`/pvz` opens **Garden Defense**, an original Plants vs. Zombies-style lane game
with native vector graphics. Defend five lanes through four waves in Meadow:
Sun plants produce collectible sun, Pea plants fire at approaching zombies,
Walls absorb bites, Frost slows enemies, and Burst clears nearby lanes.
Armored and fast zombies arrive in later waves. Each lane has one emergency
mower. Sun is a round-local planting resource, separate from permanent koins.

Select seeds with **1–5** or their cards, then click a bed to plant. Click suns
or press **Space** to collect them all. Arrows/WASD select a bed and **Enter**
plants there. **X** toggles the shovel; right-click also removes a plant.
Seeds recharge, and a wave break grants 50 sun. Win Meadow for 75 koins;
Moonlit Siege has stone beds, six waves and a 100-koin reward.

`/chess` starts White versus a compact local computer opponent. Click a piece
and a highlighted destination, or use arrows/WASD and Space/Enter. The game
supports check, checkmate, stalemate, castling, en passant, all four promotions,
automatic threefold/50-move draws, and common dead-material draws. Promotion
uses the displayed choices or **Q/R/B/N**; R chooses a rook while that dialog
is open. Otherwise **R** starts a new game. **H** (or the label below the board)
starts a new game in computer/two-player mode. Beat the computer for 60 koins;
local two-player games and draws do not award koins. The computer evaluates
bounded branches across focused ticks and stops thinking while unfocused.

`/shop` uses the same GPU popup and shows five permanent unlocks:

| Unlock | Koins | Effect |
| --- | ---: | --- |
| Snake wraparound | 3,000 | Optional wrap rules; a full board earns 30 koins |
| Moonlit Siege | 7,500 | Six-wave garden with stone planting beds |
| Walnut chess board | 1,000 | Wood colors and ivory pieces |
| Prism Peggle board | 5,000 | Extra peg arrangement and angled brick arcs |
| Aurora celebrations | 1,500 | Pink/blue victory effects across the games |

Click a card or select it with arrows and press Enter to buy. Purchased items
are equipped immediately; selecting an owned item toggles it without spending
again. Gameplay options apply to the next round. All base games and retries
remain free. Purchases, ownership, equipped items and the remaining balance
are committed together in the existing wallet file; old balances migrate on
load. Appearance presets never include or reset purchases.

Koins appear in game/shop popup title bars and `/koins`, not the launcher search
bar. The outer padding remains clear, and backdrop capture/compute waits until
opening animations settle. Games still use the existing animated output-popup
medium without starting a shell, remain open when finished, and pause on focus
loss. Android v0.3.1 removes the wallet from its launcher header and settings
title; minigames and the shop remain desktop-only.

### Windows search and settings (v0.8.2)

App matching and sorting run on a worker with coalesced requests; stale replies
are discarded. Shell icons load on a separate worker, with only bitmap uploads
and drawing on the UI thread. Updated result lists slide in over 160 ms.
`/settings` and `/config` open a separate settings popup with checkboxes,
dropdowns and numeric controls, keyboard navigation and automatic saving.


## Desktop arcade expansion (v0.9.0)

`/games` opens the game catalog. Four additional games can be permanently
unlocked in `/shop` using koins earned inside Kalwer. There are no real-money
purchases. Existing upgrade toggles remain available; purchased games remain
unlocked and retries cost nothing.

| Game | Unlock | Controls and rewards |
| --- | ---: | --- |
| Tetris | 6,000 | Arrows/WASD move and rotate, Z rotates backwards, Space drops. Clear 40 lines; speed increases with level. Runs earn up to 250 koins from lines and score. |
| Breakout | 8,000 | Mouse or arrows move the paddle; click/Space serves. Three brick boards, three lives, up to 250 koins per run. |
| Kar | 12,000 | C chooses a car before starting, Enter/Space starts, arrows/WASD steer and brake, Space/Up activates nitro. Three laps, traffic, drift cash, police pursuits and roadblocks. Podium finishes earn koins. |
| Koom | 25,000 | Freedoom with native Doom-compatible gameplay, music and sound effects. Completed maps earn 100 koins. |

Kar uses native C++ fixed-point movement, course geometry, staged nitro, impact
responses and police fines, with original programmatically drawn artwork.
Race cash is separate from the permanent koin wallet: an arrest takes a quarter
of the current race cash. Game time, police timers and input pause on focus loss.

Koom downloads and verifies Freedoom: Phase 2 and its music soundfont on first
launch, then reuses the cached files offline. The large data files are not
embedded in the launcher. Koom runs the separate bundled Doomgeneric helper
inside the normal animated corner popup. No terminal window or external game
window opens. Arrow keys move/turn; WASD moves/strafes; Space/Ctrl fires; E uses;
1–7 changes weapons; Q opens the Doom menu. Escape closes the Kalwer popup and
R returns to WAD selection. Music and game simulation stop advancing unfocused.

Use `/wad-import "path/to/game.wad"` to validate and copy a user-provided IWAD or
PWAD into Kalwer's data directory. Left/Right selects an installed WAD; Tab
chooses its base IWAD when loading a PWAD; Enter starts. Commercial game data is
user-provided. Compatibility follows the bundled classic Doom engine, so mods
requiring other source-port extensions are not supported. Third-party licenses
and the freely distributable soundfont are documented in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Normal launcher use also earns small rewards: a successful application launch
adds 2 koins, opening a file result adds 1, and copying a calculator result adds
1. Re-copying the same calculator query during the same launcher session does
not award again. Typing and searching never award koins. Balances stay in game
and shop title bars and `/koins`, outside the search bar.

Calculator results group integer digits with apostrophes, such as
`1'234'567.89`. Large and small values also have a scientific representation;
copying keeps a plain reusable number. Decimal, fraction, mixed-number and
percentage forms remain available.

Mobile minigames follow completion of the desktop release; this desktop update
does not add games to the existing Android app.


### Daily game trials (v0.9.1)

Each locked game—Tetris, Breakout, Kar and Koom—has its own free 10-minute
allowance every local calendar day. Open it from `/games` or its command and
press Enter/Space or click Play Trial. The popup title shows the time remaining.
Only focused play uses time; loading, finished rounds and unfocused popups do
not. Usage survives normal closes and restarts. When time runs out, the game
pauses and its popup stays open. Permanent Koin purchases remove the limit.


### Native Kar pixel renderer (v0.9.2)

Kar now has a native 240×320 pixel renderer with bitmap text, sprite frames,
scene geometry and textured surfaces. The GPU presents the frame with nearest
sampling, and art loading runs off the popup thread. Windows recreates its
frame bitmap when switching between Kar and Koom; Linux reuses the texture
allocation between frames.

External art and scene packs can replace the built-in fallback graphics; see
[the art pack format](docs/kar-art.md). Commercial reference artwork is not
included in the repository or release. Focus pause, permanent unlocks and daily
trials continue to apply to both rendering paths.

### First-use game data (v0.9.3)

Kar's original sprite/scene packs and Koom's Freedoom/SoundFont data are hosted
in the `game-data-v1` GitHub release and downloaded on game workers only when
needed. The launcher contains pinned sizes and SHA-256 hashes; incomplete or
modified downloads are rejected before installation. Cached data is reused
without a network connection. Loading does not consume a daily game trial.
`/kar-import <path to art.karp>` installs custom artwork; `/wad-import <path>`
continues to install user-provided Doom-compatible data.

Koom uses absolute frame deadlines and a small playback buffer, so rendering
and pipe-transfer time no longer introduces regular audio gaps.

### Fred native popup on Linux

`/fred` opens the native Fred port in a larger popup. See [Fred setup](fred/README.md) for the local build using your own original game reference. Original assets are never included in Kalwer releases.


## Notes commands (Linux)

Notes sync directly with https://notes.aridlin.pl using its existing account API.
Type `*` to discover the commands. `*read` lists notes; `*read words` searches
both titles and contents. Up/Down selects a note and Enter opens its full text.

- `*note text` (or `*text`): save a Markdown note.
- `*someday text`, `*soon text`, `*reference text`, `*disposable text`: save with that lifecycle.
- `*task text`: save a checklist task; `*idea text`: save a project idea.
- Those capture commands without text browse the corresponding notes.
- `*sync`: fetch fresh notes. Lists refresh when entered after 15 seconds.
- `*login`, `*logout`: manage Kalwer's notes session; `*web` opens the website.
- `*help`: command list and help.

The native sign-in dialog uses your Notes username and password. The password
travels over stdin to curl and is not saved. A remembered server session is stored
in `$XDG_DATA_HOME/kalwer/notes/cookies` (normally `~/.local/share/kalwer/notes/cookies`)
with permissions 0600 inside a 0700 directory. `curl` is required. HTTPS certificate
verification stays enabled and redirects are not followed.

Requests run off the UI thread. Enter saves once; success appears only after the
server returns the saved note. A failed save preserves the typed text. If delivery
was not confirmed, check `*read` before retrying to avoid a duplicate. There is no
offline write queue. Archived and abandoned notes are excluded from the list;
done notes remain readable. Existing notes are read-only in Kalwer; edit them on
the website. Windows and Android do not yet implement the `*` notes commands.

For local development installations, build with `make LOCAL_BUILD=1`. This marks
the Linux build with a `+local.1` suffix and pauses automatic binary replacement so a
published release cannot silently remove local features. `/updates` explains
this state. Normal release builds retain automatic updates. After switching
build flags, remove `elephant-field` before rebuilding.


### Linux 0.12.0: application categories

Type `&` to browse groups, then Enter or Tab to open one. Examples:
`&games`, `&graphics`, `&office`, `&internet`, `&development`,
`&multimedia`, `&system`, `&utilities`, and `&education`.
Add text after a space to filter a group, such as `&games pinball`.
Installed desktop apps (including Wine and Flatpak launchers) and Kalwer's
built-in games launch directly from these groups.

Type `&manage` and press Enter to open the category editor. Choose a group
or type a new name, check applications, then drag rows or use Move up/down
to arrange them. Save applies changes; Cancel discards them. Turn off
Automatic for a fixed, manually selected list. Turn it on to append apps
matching the desktop category (for example `Game`, `Graphics` or `Office`)
after the checked apps, in alphabetical order. Existing selected apps keep
their saved order. Newly installed matching apps appear automatically.
Category names use letters, digits, `-` and `_`; names are case insensitive.
The category picker loads the saved settings whenever you open or filter it.

Configuration is stored atomically in
`$XDG_CONFIG_HOME/kalwer/categories-v1.ini` (normally
`~/.config/kalwer/categories-v1.ini`). Applications are referenced by desktop
file ID; missing applications are skipped. This Linux release also includes
the previously local `*` notes feature, so standard release updates retain it.
Windows and Android do not yet implement `&` categories.

`/memes` browses and searches memes.aridlin.pl with category filters, cached previews,
copy and file dragging. Upload uses a private key saved in Kalwer settings; browser
2FA remains unchanged. `/binup` browses the current paste and uploads files or text,
appending to an existing paste and copying the resulting link. In `/binup`,
choose **Clipboard** to review copied text, links, images or files, then
**Upload** to send them. On desktop, **Ctrl+V** also opens the review when
you are browsing the gallery outside a text field. Video previews use
installed GStreamer codecs (`gst-plugins-good` and `gst-libav` on Arch). Android supports both commands and accepts files or
text through the system Share menu, with a Binup/Memes destination and upload review.
Import the private Memes key once through **Key → Import file** on Android; it is
stored using Android Keystore and is never included in the APK.

## Windows feature parity (0.13.2)

Windows now supports `/file [path]`, `/memes`, `/binup`, notes commands beginning
with `*`, and app groups (`&name`, `&manage` or `/categories`) in its native host.
File and service popups use Kalwer's existing animated Direct2D frame, popup
appearance settings and right-edge placement. Downloads mixes files and folders
newest first. Other folders keep folders first. Thumbnail work is limited to two
workers for visible tiles, with a bounded cache.

Enter previews; Escape or × returns to the gallery; Ctrl+C or Copy copies a real
Windows file, and files can be dragged into other applications. Image, GIF, text
and native Media Foundation video/audio previews are supported; Open uses the
registered Windows application for other formats. Media playback pauses on focus
loss and stops on leaving the preview.

Explorer's **Send to → Kalwer** offers Binup or Memes and an upload review; it
never uploads merely by receiving a file. The shortcut is registered in the
current user's Send to folder. `kalwer.exe --share FILE [FILE…]` accepts up to 16
files. Binup appends to the current paste. Memes requires a one-time private-key
setup; Windows DPAPI protects its saved key. Notes use the same account as
notes.aridlin.pl, with an encrypted session and confirmed saves.

Windows app groups support automatic discovery, explicit selection and manual
ordering. `&favorites` and `&favourites` show saved favorites. Windows retains
Everything search, Windows application activation and native administrator
elevation. Fred remains an optional local module built with your own reference;
external desktop companions such as MALCIP retain their own installation requirements.

### Desktop appearance and updates

Open `/settings` and choose **Dither Press** under **Color theme** on
Linux or Windows. The search bar and results use clipped corners,
diagonal patterns and a green selection rail. On Linux, install IBM Plex
Mono and Archivo Black for the intended typography.

New Windows profiles start with the **Windows** theme. It uses Segoe UI,
rounded surfaces and a selection marker based on your Windows accent.
It follows the app light or dark preference and adjusts unusually light
or dark accents for contrast. Existing theme choices are preserved.

**Windows** is also available on Linux under **Color theme**. The Linux
default remains Forest. The Windows theme uses the GTK light or dark
preference and accent or selection color, with a blue fallback. If Segoe UI
is unavailable, Kalwer uses an installed sans-serif font.

**Automatic updates** is on by default for desktop releases. Switch it
off to stop the startup and hourly checks. You can still run `/updates`
to check for and install updates manually, including eligible prereleases.

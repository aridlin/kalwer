# Kalwer for Android

A native, fullscreen, translucent launcher for Android 8.0 or newer. Opening
the app focuses its search field and shows the keyboard. The green palette,
monospaced type, rounded result cards and halftone field follow desktop Kalwer;
the Android UI uses native views and a cached repeating alpha tile. The background
and translucent panels alternate between more and less transparent areas in a
halftone pattern; text and app icons stay crisp. The default Halftone mode needs no service or continuous animation loop.
Optional snapshot capture uses a temporary foreground service.

## Minigames

`/games` opens the native corner popup: Snake, Minesweeper, Peggle, Garden Defense,
Chess, Tetris, Breakout, Kar and Koom. `/shop` shows Koins and permanent upgrades;
owned upgrades can be switched on or off for the next round. Locked games have a
10-minute daily trial each. Gameplay, trials and audio pause when the popup loses
focus or the app goes into the background. Closing the popup reverses its opening
animation and returns to the previous app.

Touch controls sit below the playfield. Tap Minesweeper cells to reveal and hold
to flag; drag and release to aim/fire Peggle. Chess supports two players passing
the phone. External keyboards use the desktop game bindings. Koom's WAD button
imports a user-selected WAD; arrows select installed WADs and Base selects an IWAD.
Kar artwork, Freedoom and its soundfont download and verify on first use, then work
offline. Commercial Doom WADs remain user-provided.

Ordinary successful app launches earn 2 Koins and copying a completed calculator
result earns 1. This is local in-app progression, with no real-money purchases.
Balances appear in game/shop popup titles. Popup appearance follows its separate
settings and uses a captured backdrop when snapshot dithering is enabled.

## Performance

App labels/package names are normalized once in a process-level catalog. A query
is prepared once, each candidate is scored once, and sorting compares cached keys.
The catalog is reused on reopening and invalidated by package/locale changes, with
a 60-second metadata refresh fallback. Only visible icons are decoded on a worker;
a 2 MiB cache holds their display-sized bitmaps. Result rows and selection backgrounds
are recycled. Keyboard opening has no artificial delay.

Halftone fills use cached 8 dp tiles and one shader-backed draw per fill, without
screen-sized bitmaps, offscreen compositing layers, or per-frame circle loops.
The opacity slider changes average coverage; transparent gaps expose the prior app.

On the development machine, `SearchBenchmark` (56 queries over 1,000 synthetic app
names, second JVM pass) dropped from **1570.99 ms to 10.61 ms** after caching keys
and scores. Both runs produced the same match-count checksum. This is a local
microbenchmark; handset launch latency and frame rate depend on the device.

## Install and launch

Install `app/build/outputs/apk/debug/app-debug.apk` on your phone. This is a
debug-signed preview; Android may ask you to allow installation from the browser
or file manager you use. It includes native game code for 32-bit and 64-bit ARM and x86 devices.
The games use OpenGL ES 3.0; the launcher itself keeps its native Android views.

Assign **Kalwer** to your phone's side-button **Open app** action. Opening its
normal app icon does the same thing. The hardware binding belongs to the phone's
settings or button mapper; availability and the exact menu depend on the device.
The app also accepts `android.intent.action.ASSIST` for launchers/mappers that
send that intent, but is not a voice-assistant service.

Kalwer uses a translucent activity, so the previous app can remain visible
behind it. It does not need permission to draw over other apps, does not intercept
power-button presses itself, and does not unlock or bypass a lock screen.
Back or the top-right × closes it. System bars can be revealed with an edge swipe.

## Controls

- Type to search installed, enabled launcher apps in the current Android profile.
  Exact and prefix matches rank before partial/fuzzy matches; pinned matches lead
  the app group. Apps in a separate work profile are not included in this preview.
- Tap a result or press the keyboard's Go/Enter button to open it. Hardware
  Up/Down selects results; Alt+Enter, a long press, or the star toggles a favourite.
- If there are no app or calculator results, **Search Google** becomes the result.
  Enter opens the complete query in the default browser. Query parameters are
  encoded, including spaces, `&`, `+` and Unicode. No search is sent while typing.
  An initial `?` forces this behavior even if an app matches. A lone `?` does nothing.
- Arithmetic is local: `2+3*4`, `(2+3)*4`, `2^3`, `sqrt(16)`, `√49`, `200*5%`.
  Tap the answer to copy it. This preview shows decimal results only.
- `>` opens mobile actions, provisionally replacing the desktop PTY:
  `> wifi`, `> bluetooth`, `> sound`, `> display`, `> battery`, `> settings`,
  `> camera`, `> alarm`, `> timer 5m`, `> timer 1h30m`, `> dial NUMBER`,
  `> maps coffee near me`, `> share TEXT`, and `> copy TEXT`.
  The dialer lets you review before calling; timers open the Clock UI. These
  actions require an installed app that handles the corresponding Android intent.
  Kalwer keeps the query and shows a message if an action cannot be opened.
- The gear or `/settings` controls background opacity (30–95%, initially 72%)
  and query retention (0–30 seconds, initially 3 seconds). Favourites persist.

The app declares launcher activity visibility and uses `SET_ALARM` for clock actions. Network access fetches verified updates and optional game assets; Android confirms APK installation. Optional backdrop snapshots use explicit MediaProjection consent and a temporary foreground service. It requests no contacts, calling, accessibility, overlay, or all-files storage permission. Google/maps/sharing are handed to other apps.
Android references: [package visibility](https://developer.android.com/training/package-visibility/declaring),
[immersive windows](https://developer.android.com/develop/ui/views/layout/immersive),
and [clock intents](https://developer.android.com/reference/android/provider/AlarmClock).

## Build and verify

Requirements: JDK 17 or 21, Android SDK platform 35 and build tools 34.0.0.
Set `ANDROID_HOME` to the SDK directory (or set `sdk.dir` in an untracked
`local.properties` file). The checked-in wrapper uses Gradle 8.10.2 / AGP 8.7.3.

```sh
cd android
./gradlew :app:assembleDebug :app:lintDebug
./test-search.sh
# With an emulator/device connected:
./gradlew :app:connectedDebugAndroidTest
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n pl.aridlin.kalwer/.MainActivity
```

The host regression suite checks ranking, Google-query normalization, arithmetic
precedence/errors and timer validation. Instrumentation tests exercise installed
app discovery, favourites, explicit/implicit Google mode, actual Enter-to-browser
intent encoding, calculator/actions, and the translucent window theme.
They also check row recycling and the halftone's actual alpha values, including
that both the dots and their gaps remain translucent.

Public APKs are built with `./gradlew :app:assembleRelease`. For in-place
upgrades, the release uses the dedicated Kalwer keystore, selected by
`KALWER_ANDROID_KEYSTORE` or found at
`~/.local/share/kalwer/android-signing/debug.keystore`. The APK is non-debuggable.
Without a dedicated keystore, Gradle produces an unsigned release build.
Keep the signing key outside Git.

Halftone dot opacity follows the background opacity setting instead of being
boosted to full opacity. Dots are capped at 95% opacity even for opaque panel
colors; gaps use 40% of the dot alpha. Text and icons retain their own opacity.

## v0.3.0 appearance and backdrop snapshots

Settings now include six dither modes, six themes, dither pixel size, opacity,
and JSON config import/export. Halftone remains the default and does not capture
anything. Atkinson, Floyd–Steinberg, Bayer 4×4/8×8 and Threshold dither a real
backdrop snapshot; text and icons remain native and crisp.

Android requires screen-sharing consent for that snapshot. Kalwer briefly hides
its own view and keyboard, captures a single frame in a short-lived media
projection foreground service, restores the UI, and stops capture. No audio is
captured and no screenshot is saved or uploaded. Canceling consent keeps normal
transparency. Reopening a new Activity or using Refresh Backdrop requests a new
snapshot; it is not a live recording. Protected content remains protected by
Android. The snapshot service requests FOREGROUND_SERVICE and
FOREGROUND_SERVICE_MEDIA_PROJECTION in addition to the existing alarm permission.

Koins are device-local, kept separate from exported appearance configs. Android
has no mini-games yet; its wallet display is ready for later features.

Dither processing uses GLES 3.1 compute on a capture worker at native display
resolution. The resulting snapshot is cached; normal UI rendering performs no
diffusion or repeated capture. Launcher and popup modes are independent, with
Keep Halftone toggles. Threshold is always black and white; a separate B/W
checkbox applies to other backdrops without changing the UI theme. Unsupported
GPU contexts keep the transparent surface and report that capture is unavailable.

## Home-screen widget and updates

Add **Kalwer search** from your home screen’s widget picker. It is a resizable
search bar: tap it to open a fresh Kalwer search with the keyboard ready. Android
widgets hand text entry to the activity; there is no background polling for the widget.

Kalwer checks for updates in the background when opened, at most once every six
hours, and downloads newer APKs automatically. Downloads must match the release
SHA-256, Kalwer package name and installed signing certificate, and have a newer
version code. A prompt offers installation through Android’s package installer;
Android may first ask you to allow installs from Kalwer. `/updates` checks manually
and also includes prereleases. Checking/downloading never blocks launcher startup.

## Files, copy tools and app groups (0.5.0)

`/file` opens Android's document picker at Downloads on first use. Pick a file
for an in-app image or text preview, Copy, Open, or Android's Share chooser.
Text previews read at most 64 KiB. Hold a file in the folder grid for actions;
a hardware Ctrl+C copies the selected file URI. Image previews can be held and
dragged into another app in supported multitasking layouts.

Use **Bookmark folder** to grant access to a folder and save its shortcut. The
last bookmarked folder opens next time; hold its chip to remove the bookmark.
Folder contents sort newest first. The grid recycles visible rows, limits image
work to two workers and keeps a bounded thumbnail cache. Folder access uses
Android's document grants, including provider/cloud folders; no all-files storage
permission is requested. Popup surfaces follow popup appearance and can reuse
the existing optional, consented dither snapshot.

`/wemote word` searches the shared desktop emoticon catalog and copies a chosen
face. `+200b`, `+U+1F600` or `/unicode` looks up a code point or searches common
Unicode character names. Text indexes load only when first requested.

`/categories` creates manual app groups. Use `&work` or `&work query` to browse
or filter a saved group; `&favourites` shows pinned apps. Groups are local to the
phone's installed applications.

These ports adapt file transfer to Android document/Share APIs and app grouping
to touch controls. Desktop shell jobs, SSH configuration and plocate indexing
remain platform-specific.

`/memes` and `/binup` use native styled gallery/upload popups. Share files or text
to Kalwer from another app, choose Binup or Memes, and confirm Upload. In
`/binup`, tap **Clipboard** to review copied text, links, images or files, then
**Upload** to append them to the current paste and copy the resulting links.
Memes uses a private upload key. Import it once
with Key → Import file. Android Keystore protects the saved key; no key is
packaged in the APK. Downloaded previews share read-only content URIs.

Android 0.5.0 uses a new signing certificate because the original 0.4.1 private
key could not be recovered. Installing it over the old public APK is not possible;
uninstalling the old app clears its local settings and game data. The release
build now keeps a dedicated private Kalwer signing key outside the repository
so future updates retain the same certificate. CI-generated debug APKs are not
used as release assets. `KALWER_ANDROID_KEYSTORE` can select an existing key.

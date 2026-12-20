<img alt="Bite DJ logo - vert color on dark" src="https://github.com/user-attachments/assets/7d24793a-7660-4c75-906b-6f83c201619f" />

By Deckshark

# BiteDJ

BiteDJ is an independent project based upon the free and open source Mixxx DJ software and is distributed under the GNU General Public License v2.0. Support requests regarding BiteDJ should be directed at its maintainers.

All changes in this fork were made from the upstream base revision **Mixxx 2.5.6**.
Since 1.0-5 the fork also carries the upstream 2.5 stable branch up to what will
be tagged 2.5.7 (bug fixes, controller mapping fixes and translations only); the
project version stays 2.5.6 until 2.5.7 is tagged.

Bite DJ targets a fixed-function, embedded, linux-based, touchscreen-driven DJ unit with a USB-drive-centric library model. Many changes below exist to serve that appliance model — no keyboard, no mouse, no local music library, no modal dialogs, and a hard CPU budget.

## Community

* [Blog](https://www.deckshark.us/blogs/news)
* [Discord](https://discord.com/invite/WJw6vdZKwQ)

## Releases

The sections below describe the fork as a whole. In brief, by release:

- **1.0-6** — four decks on a two-deck controller with per-side deck buttons, vertical
  waveforms, Loop / Jump pad drawers with retunable amounts, annotated cue comments,
  rekordbox's own waveforms revealed as the track loads, sub-pixel waveform scrolling, Settings → System → Reset, an in-memory library
  database and session-only settings to spare the internal storage, drive analysis
  writes and Rekordbox / Serato imports off the GUI's critical path, loaded tracks
  kept whole in the page cache, and the master EQ shelf NaN fixed.
- **1.0-5** — upstream 2.5.7 fixes, non-blocking USB History (time-sliced imports
  that adopt the drive's analysis), selection kept by location on re-sort, MIDI
  controller auto-reconnect, FLX4 crossfader soft takeover, RELOOP/EXIT 4 beat
  loop, engine stall fixes (`ControlNotifier`, `EngineCallbackProfiler`),
  ReplayGain off, and the 1.0-4 ALSA ring and logical-device changes reverted.
- **1.0-4** — Rekordbox beat grids and keys used natively with a per-track RB | BITE
  source choice, harmonic key match tinting, library search box with RELATED
  chips and All Tracks per drive, beat grid drawn on the overview, downbeat
  Align, on-screen keyboard control, SHIFT+jog search and ALSA crackle fixes, a
  GUI stall watchdog, and headless screenshot tests. Plus fixes from NauticMixxx.
- **1.0-3** — On Air load gate for playing decks, debug-log export to USB,
  recording and Browse hardening, Rekordbox import robustness, multi-partition
  drive LEDs.
- **1.0-2** — full FX parameter pane with beat-period controls, beat grid editor,
  beat grids and keys stored on the USB drive, CJK fonts, drive-playing LEDs.
  Plus community contributions: elapsed/remaining time mode, CDJ-style browser
  navigation, reorderable library columns, Rekordbox HFS+ detection, hidden ALSA
  logical devices.
- **1.0-1** — audio-path resilience (device-loss watchdog, USB-dropout recovery,
  RT priorities for the disk path), EQ/Isolator modes, USB-only history, WAL
  library database, Latency/Quality preset. Plus community contributions: memory
  cue controls, CFX Filter effect, Inter UI font, per-user removable-media roots.
- **1.0** — initial release.

## Credits

- Pablo Feijo's [Custom Bite DJ](https://github.com/pablo-feijo/custom-bitedj) —
  FX pane parameter metadata (`_is_mix`, `_beat_period*`, `<ShowParameterValue>`),
  recording, Browse and Rekordbox hardening.
- Tyler "subsect"'s PiFlex — origin of the beat grid editor; engine, library and
  Rekordbox ANLZ/PDB fixes.
- Kyohei Okuno — memory cue controls, CFX Filter, time mode switching, CDJ-style
  browser navigation, column reordering, and several fixes.
- Nautic Software's NauticMixxx — Echo read-head fix, `export.pdb` row
  initialization, selection survival across drive re-plugs, controller and
  sound-device teardown ordering.

---

## Rebrand

- Renamed Mixxx → **Bite DJ** throughout the user-facing product: binary `bitedj`,
  application id `us.deckshark.BiteDJ`, data directory `~/.bitedj`, effect ids
  `us.deckshark.effects.*`. The C++ `mixxx::` namespace, controller scripting API,
  and upstream copyright/attribution are deliberately unchanged (GPLv2).
- The fork is versioned independently of upstream: `BITEDJ_VERSION` drives the
  product name and version everywhere the user sees them, while the Mixxx base
  version still keys the config upgrade path and the manual URLs.
- Removed "mixxx" from the system version info string; added a version label widget
  (`WVersionLabel`) and firmware release info to the system settings page. The
  firmware version is read from `VERSION=` in `/etc/os-release`.

## Platform & build

- Pruned all sources and build configuration unrelated to Linux — Windows, macOS and
  iOS packaging, `nativeeventhandlerwin`, Apple libs, WiX installer, and the
  associated build scripts.
- Stripped QML (`src/qml`, `res/qml`) and Qt PrintSupport from the build to save
  image space.
- Removed all upstream default skins; the BiteDJ theme is the only skin. It began
  as a git submodule and was later flattened into a normal directory tree in
  `res/skins`, since it is effectively the default theme now.
- Added an Arch Linux build environment script and a documented aarch64
  cross-build script.
- GitHub workflow runs the unit tests on every PR.
- Committed the upstream lint/format configs, an interactive merge-conflict
  resolver, and `tools/resolve-branding.sh`.
- The Debian package depends on `fonts-noto-cjk`.
- Fixed all `-Werror` warnings.

## Real-time & performance

- Native CPU pinning and `rtprio` support (`src/util/rtscheduling`); the main thread
  now runs with real-time priority. Note that plain `QThread::start()` inherits the
  RT policy, so worker threads must pass an explicit priority. Since 1.0-6 the main
  thread sits at `SCHED_FIFO` 47, and the waveform frame clock (`VSyncThread`) runs
  at `SCHED_FIFO` 49 so its wake-ups no longer slip behind other work.
  `rtscheduling.h` documents the whole ladder.
- The two hops between the audio callback and the disk run at real `SCHED_FIFO`
  priorities; analysis is demoted to `SCHED_BATCH`/nice 19 with the weakest
  best-effort I/O priority. (QThread priorities are no-ops under `SCHED_OTHER`,
  so waveform rendering could otherwise preempt the fetch of samples about to be
  played.)
- Gave the audio engine thread a unique name.
- Default `KeylockEngine` forced to SoundTouch — RubberBand's phase vocoder is too
  expensive on the target hardware.
- Idle CPU reduction: paused decks no longer run the full DSP chain over silence, and
  waveforms no longer repaint at 60 fps when static.
- Minimum analyzer thread count raised to two.
- Reduced latency on the track-list jog wheel; selection changes now do a cache-only
  track lookup (`GlobalTrackCache` + `TrackRef`) instead of a full `getTrack()`, with
  the real load deferred to deck load.
- Underruns are counted in the callback and logged in aggregate, with the network
  stream reported separately from the sound card.
- `ShoutConnection`s are created only while broadcasting is on and the profile is
  enabled, and no default profile ships (the target kernel has no IP stack).
- External-library models (Rekordbox, Serato, …) look up a track's row through a
  location hash built on `select()` instead of a linear scan.
- **SHIFT+jog search** no longer starves the GUI, the controller and the other deck:
  above 8× the reader keeps one speculative request in flight and decodes it on
  `SCHED_OTHER`. The audio callback no longer allocates on a cache miss.
- The ALSA output ring uses two periods. (1.0-4 added a third period for extra
  headroom; 1.0-5 reverted it.)
- **Deferred control notification**: the engine no longer emits `playposition`
  itself. A `ControlNotifier` thread sends the change to its listeners, so the audio
  callback no longer blocks on Qt's queued-signal mutexes (seen as a 10 ms+ stall
  and an output underflow). Controls opt in with
  `ControlObject::enableDeferredNotify()`; `playposition` is the only one.
- **`EngineCallbackProfiler`** logs callbacks that put the output at risk with the
  time split into engine, copy and write, page faults and context switches, every 5 s
  from the main thread. Since 1.0-6 "at risk" means a late start, less than 1.5
  periods queued at the start, less than one period left at the return, an underflow,
  or a major fault. A callback that only ran long is counted, and the summary carries
  both counts, logged with the next callback at risk or once a minute. With four
  decks the old rule wrote tens of thousands of lines per hour. In debug mode a
  watcher samples the engine thread's state and stack once a callback has run into
  the last period of audio queued when it started (at least 3 ms, one period when the
  queue is unknown), and again 7 ms later.
- A deck's linear, SoundTouch and RubberBand scalers are sized from
  `[App],samplerate` when the deck is built, not inside the audio callback on its
  first load. That allocation cost 12–24 ms and made every deck's first load underrun.
- **`TrackPageCache`**: a file loaded in a deck is read whole into the page cache at
  load, on a background thread at the lowest best-effort I/O priority, and kept until
  the last deck unloads it, so cues, loops and seeks never go back to the stick. Files
  only the analyzer reads are dropped (`POSIX_FADV_DONTNEED`) every 10 s and on
  release, which stops them crowding graphics memory and stalling the GUI for seconds.
- The waveform logs "Waveform frame pacing:" every 10 s when frames start more than
  half an interval late.
- **ReplayGain is off** — both the analysis and the gain, whatever `mixxx.cfg` says.
  Measuring it read the whole file off the stick at load and drove the shared USB
  host into xruns. Tracks play at their mastered level, adjusted by trim.
- `--log-stderr-level <level>` caps what goes to stderr while `mixxx.log` is open.
  Critical and fatal messages still go to both. Unset, nothing changes.
- Analysis workers stop and wait at shutdown instead of being killed, so results
  being written are not lost (cancel-on-eject is kept).
- The macOS theme-switch re-polish is compiled for macOS only, so the GUI thread does
  not pay for it on the target hardware.
- **`GuiStallWatchdog`** logs what the GUI thread is stuck in once it stalls for 1 s:
  state, wchan, the current syscall and its file, the kernel stack, and one
  user-space stack per stall (module+offset for `addr2line`). The end of the stall
  is logged with its length.
- Opening a playlist no longer waits on other database writers: `setModelSetting()`
  skips the write when the stored value already matches. Showing a Rekordbox or
  Serato playlist that holds the GUI thread for 250 ms or more logs a warning.

## Audio path resilience

- **Device-loss watchdog** in `SoundManager`: PortAudio never reports device removal,
  so stream liveness and per-device callback ticks are polled and a dead device is
  torn down (`outputDeviceLost()`). `AudioDeviceSettings` retries every 3 s until the
  configured device returns; `SoundManagerConfig::relinkDeviceIds()` re-matches the
  device by name since its PortAudio index and ALSA `hw:X,Y` change on re-plug.
- **USB dropout recovery**: a short or empty read no longer shrinks a track's
  readable range for good (which left the deck silent while the transport kept
  moving). `CachingReaderWorker` re-opens the file in place and retries, shrinks the
  range only when a fresh decoder stops at the same frame, and ejects the track only
  if reads keep failing past a time limit. Read failures name the deck in the log.
- When the reader's chunk request FIFO is full, `CachingReader` wakes the worker and
  stops hinting instead of logging once per chunk from the audio callback.
- Fixed `EngineEffectChain`'s dry-plus-wet mix writing one sample past the end of the
  buffer.
- ALSA logical PCMs (`default`, `pulse`, `dmix`, surround aliases) were hidden from
  the device list in 1.0-4; 1.0-5 reverted the filter, so they are listed again.
- `SoundManager` closes the clock reference first and opens it last; blocking streams
  abort instead of draining.

## Touchscreen UI

- Removed the mouse/keyboard interaction model: dialog boxes globally removed, menu
  bar auto-hidden at start, tooltips globally removed. (The preferences dialog was
  later restored for service use.)
- Added an inline notification strip (`Notifications`, `WNotificationStrip`) that
  replaces warning dialogs, including a busy state with sticky publish. Sound-device
  dialogs route through it while preserving config. Error text is no longer clipped
  at the start of the message bar. `Notifications::publishWithAction()` lets the
  strip offer a tappable action; tapping elsewhere, the 5 s auto-clear, or any later
  message drops the action without running it.
- Auto-focus library widgets and repurpose the wheel push.
- Library sidebar hides itself when a leaf node (playlist) is tapped.
- Track browser made responsive to touch and drag (`TouchScrollFilter`). A double tap
  in a track list no longer loads the track (too easy to do by accident); Return and
  controller `GoToItem` still load. A finger left down after a double tap now
  scrolls instead of dragging out a selection.
- `ContentDragScroller` provides drag-scrolling for in-skin panes.
- Top tab buttons and the settings sub-tab bar changed from toggles to single-shot
  buttons.
- `WPushButton` gains `<Repeat>`, with optional `<RepeatDelay>`/`<RepeatInterval>`:
  holding a button repeats its action, accelerating to a floor.
- Screen rotation support, moved in settings from USB to Power so it is not pressed
  by accident, and condensed into a shared row with power controls.
- **High-contrast mode** for daylight use (`src/skin/highcontrast`,
  `ImgHighContrast`), including inverted Q icon, light BEAT FX dropdown, and a
  dropdown arrow asset.
- **CJK text**: Settings → Library → CHARS (AUTO / JP / SC / TC / KR) inserts the
  matching Noto Sans CJK regional font after the first font in every skin
  font-family list and sets it as the application font (`CharacterPriority`). AUTO
  uses the UI locale and falls back to JP. Changes rebuild the skin after a 700 ms
  debounce.
- Global UI font changed from Monospace to Inter.
- **On-screen keyboard**: Bite DJ decides when the kiosk's keyboard shows. On every
  `focusChanged` it sends `osk-supervisor` (pid in
  `$XDG_RUNTIME_DIR/osk-supervisor.pid`) `SIGUSR2` when a text field has focus and
  `SIGUSR1` otherwise; a press inside the focused field asks again after the
  keyboard's hide key. A press outside the field, Enter and Escape clear its focus
  so the keyboard hides (Enter is left alone in multi-line editors).
- The FX / KEY / GRID panel is pinned at 224 px, so the waveforms beside it no longer
  jump on each tab switch.
- Quantize and keylock buttons have no border. While on they are filled with the
  full-strength icon; while off they are unfilled with a dimmed icon.
- `<RepaintOn>[Group],item</RepaintOn>` on a WidgetGroup repaints the group and every
  child once that control changes. The top bar uses it for `[BiteDJ],four_decks`.
- The Overview page's bottom row (deck strips and drawers) is a fixed 150 px, so
  opening or closing a drawer no longer moves the page.
- Fixed white-background artifacts when changing pages, and the white waveform flash
  on tab switch (the GL window container's autofill palette before first buffer swap).

## Settings pages (in-skin)

The preferences dialog is not usable on a touchscreen, so most configuration moved
into the skin as dedicated pages backed by new settings objects
(`AudioDeviceSettings`, `ControllerSettings`, `SystemSettings`).

- **Devices** picker for MIDI and audio auto-route (`WControllerList`,
  `WAudioDeviceList`), with the ability to hide virtual controllers. Startup lands on
  Settings → Devices when no audio device or no MIDI controller is configured.
- **Audio** broken out into its own sub-page. Device selection is debounced with a
  3s cooldown and renders the "applying settings" message pre-emptively. A
  **Latency/Quality** preset moves sample rate and buffer size together
  (44.1 kHz/256 frames vs 48 kHz/1024 frames).
- Audio/Device changes are **staged behind an explicit Apply**, and taps queued during
  apply freezes are dropped. Rescan and Apply are greyed out while any deck is
  playing, to prevent audio dropouts.
- **General** page: **On Air** setting (`[BiteDJ],load_into_playing`) — Allow | Warn
  | Block — for loading onto a playing deck (see Decks). Deck crossfader
  assignment is a single Xfader row with tap-to-cycle A / THRU / B buttons.
  **Wave Follows** has EQ and Trim chips (EQ replaces the old Apply Waveform EQ
  row); with Trim off (`[Waveform],apply_trim_to_waveform`) the scrolling waveform
  is drawn at 1×, scaled to 70% so it stays inside the beat lines. **Decks: 2 | 4**
  (`[BiteDJ],four_decks`) adds decks 3 and 4 (see Decks), and **Wave Horz | Vert**
  (`[BiteDJ],vertical_waveforms`) picks the Play page layout (see Waveforms). Key
  reads CAMEL instead of CAMELOT, and the Played reset sits in the Clear row.
- **EQ** settings page, later folded into a new top-level **Levels** page with knobs
  for booth, master and headphone levels. Master/Booth/Phones gains and the master
  graphic EQ go straight to `mixxx.cfg` (`[BiteDJ],master_gain`, `booth_gain`,
  `head_gain`, `master_eq_1..8`) so they survive a power-off at the wall; the EQ copy
  wins over `effects.xml`.
- **EQ / Isolator mode** (`[BiteDJ],eq_mode`): one global choice of how a turned-down
  knob cuts. EQ bottoms out at a finite shelf; Isolator (the default) reaches silence
  at the stop. The curves cross at half travel. Honoured by the deck EQs, the master
  graphic EQ and the waveform tint. The master EQ's LOW and HIGH shelves are floored
  at -40 dB, since the shelving design has no real solution below about -41 dB and
  Isolator's -60 dB turned the main and booth output into NaN; the peaking bands keep
  the full -60 dB. The deck EQ parameter now uses a linear taper,
  which also puts MIDI 64 exactly on the detent.
- **Library** page fits the 480×420 panel: each column has one button that cycles
  OFF → XS → S → M → L (`[Library],column_size_<name>`); hiding the last visible
  column is refused. **Key → RB** (`[Library],rekordbox_key`, default on) shows the
  key a scanned rekordbox export gives a track in every library view (painting only;
  sorting and `~key:` searches use each view's own column). **Match** (Off / Key /
  ±1 / ±2) sets the harmonic match tint (see Track browser).
- **USB** drive management page with per-drive eject, power off, a scrollbar, and a
  live-updating drive list. Devices view also gained a scrollbar.
- **System** page with firmware release info and logging configuration.
- **Reset** (factory reset) in the System page's footer, next to the version label.
  It arms `[System],factory_reset_arm`, and the footer turns into "Reset All?" with
  Confirm / Cancel, as Power does. Confirm (`[System],factory_reset`) writes
  `/run/bitedj-factory-reset` and exits with code 0, so whatever relaunches Bite DJ
  can do the wipe while Bite DJ is not running (it holds the database open and would
  rewrite `mixxx.cfg` on exit). The read-only `[System],factory_reset_enabled` is 0
  while any deck, sampler or preview deck plays or a recording runs; Reset and
  Confirm follow it, the handler checks it again, and a pending question is dropped if
  a deck starts.
- Key notation, waveform style, tempo range percent, filtered-waveform EQ
  (`ApplyEqToWaveform`), vinyl brake, cue gating, and elapsed/remaining time mode
  are all now settable from the UI.
- Clear-cache controls: clear cached waveforms, and fully clear all analysis data —
  including the analysis databases on attached USB drives.
- Settings flush to disk after a UI change, with durable writes to `mixxx.cfg`. An
  autosave runs 1 s after a change, and since 1.0-6 at least 5 s after the last one.
  Note that the autosave rewrites the whole file from memory, so a small set of keys
  (`usb_drive_path_*`) are treated as file-authoritative.
- **Session-only keys** (`isSessionOnlyConfigKey`) are kept in memory and never
  written: deck, sampler and preview deck `keylock`, `quantize` and `loop_anchor`;
  `[InternalClock],bpm`; `[Recording]` `Directory`, `Path` and `CuePath`; and
  `[SettingsTab],current`. Every boot starts with keylock on for the four decks (off
  for samplers and the preview deck), quantize on, the clock at 124 BPM and
  recordings unset. Lines that older releases left are ignored and dropped on the next
  save.
- **`effects.xml` autosaves.** It used to be written only on a clean exit, which an
  appliance switched off at the wall never has. `EffectsManager` now compares the live
  state with the file every 5 s and rewrites it only when they differ, via `QSaveFile`
  with fsync and a directory fsync. FX unit mix, routing, focused effect and parameter
  view are persistent controls.
- At `--log-level debug`, `mixxx.cfg` and `effects.xml` saves log the keys and bytes
  written, the write and fsync time, the spacing between saves, and the session-only
  keys left out.
- Empty audio output device is no longer persisted to `mixxx.cfg`.
- Music library path is no longer requested at startup when unconfigured.

## USB drives & library

The library is drive-first: a stick carries its own metadata, and nothing is expected
to live on the unit.

- USB drive management, eject, and power-off capabilities (`src/util/usbdevice`,
  `WUsbList`), including MIDI-triggered drive-level eject. Ejecting a drive ejects
  every filesystem belonging to it.
- Removable media is also detected under per-user automount roots
  (`/media/$USER`, `/run/media/$USER`).
- Tracks are evicted from the global cache on eject so the OS unmount succeeds
  (release is asynchronous — the reader worker's FD close and cache eviction are both
  queued, so the unmount must be retried after pumping the event loop).
- Analysis cache split to be per-filesystem based on track file location
  (`FsAnalysisCache`), with the home-directory cache disabled by default; the
  filesystem cache is unloaded when its drive is ejected.
- **Beat grids and detected keys live on the drive** in `FsAnalysisCache`, next to
  the waveforms. The home library table keeps only the BPM float and key text for
  browsing and search, so the library database can be thrown away without losing
  analysis. Read-only drives skip the save quietly.
- **Drive analysis writes run off the GUI thread.** `TrackDAO`'s saves to a drive's
  cache go to `FsAnalysisWriter` (`SCHED_BATCH` nice 19, best-effort I/O), which
  coalesces them per track; until a save lands, `TrackDAO` and `RekordboxAnalysis`
  read its beats and keys from the queue. A slow or failing stick used to freeze the
  interface for tens of seconds. Eject (bounded at 10 s, and again in the unmount
  retry loop), Library → Clear and shutdown flush it.
- A drive's `analysis.sqlite` uses `journal_mode=WAL` (stored in the file, so set once
  per drive): a commit is one append and one fsync on FAT, and readers no longer wait
  for a writer. A write-protected drive opens with `immutable=1`.
- New per-drive stores under `.bitedj/` on the stick: cue overrides
  (`FsCueOverrideStore`), track metadata/ratings (`FsMetaOverrideStore`), play history
  (`FsHistoryStore`), and sampler banks (`FsSamplerBankStore`), all on a shared
  `FsStore` base.
- Cue points and ratings set in Bite DJ persist and override those from other
  libraries, across USBs.
- Sidebar reworked for the appliance: dropped `/` from Computer, dropped Recordings
  and Analyze. Computer (Browse) has no Quick Links and shows only Removable
  Devices; a stale `[Browse],QuickLinks` key is ignored.
- **History is USB-only**: sets live on the drive they were played from. Local
  setlogs were dropped entirely and those left by earlier versions are purged. All
  history reads and writes run on `FsHistoryWorker`'s own thread (a single append to
  a USB stick has been measured at over three seconds).
- **Opening a drive or set under History no longer freezes the UI.** A set shows the
  tracks the library already knows at once, looked up by location only. The rest are
  imported one per event-loop turn, after the set has stayed on screen for 600 ms,
  and the work is dropped when the DJ moves on. The drive or set being read shows a
  spinner in the sidebar and in the library breadcrumb.
- Importing a track **adopts the grid and key already stored on the drive** and only
  writes what the drive lacks. It no longer deletes another unit's analysis, which
  used to cost two synced FAT commits per track.
- The library database is **kept in memory** (SQLite memdb, `file:/mixxxdb?vfs=memdb`,
  shared by every connection in the process), never on the internal storage: it is
  an index of what the drives hold. `DbConnection::Params::keepAlive` holds the
  pool's prototype connection open so the database outlives per-thread connections.
  Connections use `journal_mode=MEMORY`, `temp_store=MEMORY` and a busy handler that
  retries every 1 ms. (1.0-1 through 1.0-5 kept it on disk in WAL mode.)
- Playlists, Crates and Auto DJ would only ever live in that index, so they are
  hidden from the sidebar and the track menu. **History is hidden while no USB drive
  is mounted**, and shows as soon as a drive's sets appear.
- Rekordbox and Serato scans read the drive fully before writing, and since 1.0-6
  **import in batches** (`BatchedTransaction`, `library/queryutil.h`): a commit every
  512 rows, only between whole tracks and whole playlist or crate entries, with the
  lock left free for 2 ms between batches. A library read during an import waits
  about 4 ms at most, where it used to wait out the whole import. A parse started by
  tapping a device shows the loading spinner on its sidebar row.
- Rekordbox/Serato sidebar entries are hidden while no matching USB device is mounted.
  Devices stay hidden until all of their playlists have loaded, and all playlists for
  a device appear at once.
- Drive polling raised to 5s with a background poller on `RekordboxFeature`; drives
  are removed after 3 consecutive empty scans.
- Fixed stale Rekordbox device identity: devices were keyed by mount name rather than
  volume, so a reused name showed the previous drive's library, and stale playlist
  rows broke re-plugged devices.
- External drive references are removed from the track browser when the filesystem is
  ejected, and an open playlist closes back to the sidebar browser on eject.
- Every Rekordbox drive and Serato library gets an **All Tracks** entry first in the
  sidebar.
- Ejecting a stick closes its analysis cache through the stored connection handle,
  so the "does not belong to the calling thread" warnings are gone.
- **Drive LEDs**: `[BiteDJ],drive<N>_playing` (read-only) is 1 while a track from any
  partition of the drive in USB port N is playing in a deck, sampler or preview deck.
  The hidden `bitedj.midi.xml` mapping sends it to the eject daemon, which flashes
  that port's LED. `PortMidiController` is marked open before its mapping is applied
  so the first output values are actually sent.
- **Debug-log export**: tapping a drive's name three times within a second in
  Settings → System → USB Drives writes `/var/log` to the drive root as
  `bitedj-<firmware>-<timestamp>-debug.tar.gz` (script in
  `res/support/debuglogexport.xml`). It is written under a hidden `.partial` name and
  renamed when complete, runs niced off the GUI thread's `SCHED_FIFO` priority in its
  own process group, works with BusyBox tar, and is cancelled and cleaned up if the
  drive is ejected.

## Rekordbox & Serato import

- Backported upstream HFS+ Rekordbox database detection (mixxxdj/mixxx#16895).
- A truncated or corrupt ANLZ file no longer fails the track load: beats and cues are
  read in separate passes that each catch their own parse error, and the notification
  strip says some analysis could not be read.
- Exports without an `.EXT` file now get their beat grid from the `.DAT`.
- Tracks may share one ANLZ file (`analyze_path` is no longer UNIQUE); a track whose
  local row can't be found is skipped with a warning.
- `export.pdb` page chains are checked against the file size and for cycles, and
  table page indices are no longer truncated to 16 bits. The playlist tree skips a
  folder that is its own ancestor.
- New indexes on `(rb_id, device)` and `(playlist_id, position)` make import lookups
  no longer quadratic under the database write lock.
- **Rekordbox beat grids and keys are used natively** for tracks from any view. They
  are tagged and never stored in Bite DJ's `.bitedj` analysis slots, so the rekordbox
  and Bite DJ analyses both survive; analyzers no longer re-analyze rekordbox keys.
  Legacy drives with imported data in Bite DJ's slots are recognised.
- **RB | BITE** source choice on the GRID page, made per track. RB is the default
  whenever the track's rekordbox grid can be read; a missing or unreadable ANLZ grid
  puts the track on BITE. The pick is stored on the drive (`analysis_source` in
  `.bitedj/analysis.sqlite`) and mirrored in `[ChannelN],analysis_source`.
- Rekordbox grids are **read-only**: `BpmControl` and the track menu's BPM scale
  refuse to edit them, and under RB the GRID page hides its edit buttons. Switching
  source swaps the grid without an undo entry and clears the undo stack; BITE edits
  land in Bite DJ's own `beats_cache` slot on the drive.
- Bar lines sit on rekordbox's own beat 1s: the import anchors the bar count on the
  PQTZ beats marked as beat 1, and the renderers restart the count on each later
  anchor. PQTZ positions are kept on whole frames. A PQTZ grid with one exported
  tempo whose beats only wander by millisecond rounding becomes a constant grid.
- A file imported into rekordbox more than once (several track IDs, one file) no
  longer loses its later copies or the playlist entries that name them; All Tracks
  lists it once. Playlist entries resolve through a track-ID → row-id hash.
- **Rekordbox waveforms**: a track that plays with rekordbox's analysis shows the
  scrolling waveform rekordbox drew (ANLZ `.EXT`: PWV5 colour, else PWV3 blue,
  `RekordboxWaveform`), and the waveform analyzer never decodes the file to draw one;
  on a slow stick that took close to a minute per track. The waveform and the overview
  fill in front to back as `TrackPageCache` reads the file into memory
  (`loadedFraction()`), so the drawn part is what plays without waiting on the drive.
  A rekordbox waveform stays `SaveState::NotSaved`, so it never reaches the drive's
  analysis cache. Bite DJ's waveform is still computed under BITE or for a track
  rekordbox never analysed. `WOverview` redraws a summary that grows, and restarts its
  pixmap when a different summary replaces it.
- `rekordbox_pdb` initializes `row_ref_t::m_body`, so a corrupt export can no longer
  free an uninitialized pointer.

## Track browser

- `LibraryColumnControl` for in-skin column visibility and width, with self-healing
  layout and an enforced minimum width for the rating column. Columns can be
  reordered by dragging the header; order is persisted per model, while Bite DJ's
  visibility and widths stay authoritative.
- `BrowseTableModel` columns tagged with `kHeaderNameRole`; Filename column hidden by
  default; Duration renamed to Time; Key column honors `[Library],key_notation` and
  sorts correctly on external libraries.
- `BrowseThread` can no longer lose a folder tap; a per-request generation discards
  stale rows from the previous folder, and rows arrive in batches of up to 100 (or
  every 100 ms) through a bounded queue rather than with a 20 ms sleep per file.
- Missing tracks are colored red in the browser and can only be clicked once; the
  "file not found" filename is truncated to 32 chars to stay readable on a small
  screen. A valid loaded track is no longer cleared from a deck when the incoming
  track's file is missing.
- Already-played tracks are colored blue (`PlayedTracks`).
- **Search and RELATED**: the library top bar has a search box and a RELATED button
  showing chips for the last selected track (KEY harmonic, BPM range, ARTIST, GENRE,
  ALBUM). A tap adds a chip's terms, a tap on a lit chip removes only its terms, and a
  chip replaces terms on its own field. D1 | D2 swap the chips for that deck's
  playing KEY and BPM, following the deck live until tapped again or ejected.
- Search filters on Rekordbox and Serato tables are narrowed to columns the table
  really has, and key filters match key text through a `key_text_id()` SQLite
  function, so artist and key searches no longer empty those views. Browse folders
  keep plain word search.
- **Harmonic match**: tracks whose key mixes with the reference deck's pitch-shifted
  key get a green row tint in the library, Rekordbox/Serato and Browse views (the
  played tint still wins). The reference is the audible deck, else a playing deck,
  else the deck loaded last, so it works without a controller.
- `WLibraryTableView` caches its selection as row numbers, which survive a re-plugged
  drive resetting the model.
- Re-sorting or searching a Rekordbox, Serato or Browse view keeps the selection by
  track location instead of importing tracks to get their IDs
  (`TrackModel::trackIdRequiresImport()`). Reopening a Rekordbox playlist no longer
  stalls the GUI for seconds.
- From upstream 2.5.7: no beat grid is made from an imported BPM without a valid
  sample rate; false-positive missing tracks and the Hidden/Missing mismatch are
  fixed; a cancelled scan can be resumed; deleting history keeps last played times;
  a one-row view selects its row on cursor move, so jog browsing works in one-track
  playlists; track menu and header menu keys are fixed.
- BPM displayed to one decimal; BPM-locked indicator removed from the browser to
  reduce clutter; BPM now shown alongside key in the deck widget-group summaries.
- Cover art plumbing removed from the track model.
- Track loading is disabled when the library page is not the active page.
- The currently-playing track is identifiable from the track overview when switched
  to the browser.
- Fixed a segfault when hovering the "search related tracks" context menu item.
- Computer-tree leaf collapse fixed for subdirectories containing only hidden entries.

## Decks, cues & jog

- **On Air load gate** (`[BiteDJ],load_into_playing`): Allow (stock behaviour — the
  deck stops and the new track loads), Warn (the load is held until the DJ taps LOAD
  on the notification strip before it times out), or Block. Only decks are gated;
  samplers and the preview deck load as before. Default is Warn (Allow before 1.0-6).
- **Four decks** (Settings → General → Decks: 2 | 4, `[BiteDJ],four_decks`) on a
  two-deck controller. The top bar's ends show the deck each side of the controller
  drives: left of PLAY `[BiteDJ],deck_left`, right of SETTINGS `deck_right`. A tap
  (`deck_left_next` / `deck_right_next`) moves that side to the next deck the other
  side is not on, wrapping, so each side always has one deck and the sides can swap.
  Every launch starts on 1 | 2. `DeckLayer` publishes both in the read-only
  `deck_layer`, which `MidiController` and the legacy script interface follow:
  mappings keep addressing `[Channel1]` / `[Channel2]`, including keys that name a
  deck inside another group (filter, EQs, Beat FX channel select). A switch moves
  script connections and repaints them, rebuilds XML outputs, re-arms soft takeover,
  releases a held jog wheel, and moves open drawers and GRID pages. Decks 3 and 4
  start each launch on crossfader Thru, and going back to two decks is refused while
  deck 3 or 4 plays.
- In four-deck mode the Play page has a waveform row per deck with quantize, keylock
  and the beat loop size on its header line, and decks 3 and 4 join every deck
  picker (FX routing, sampler SOURCE, RELATED D3 / D4, Xfader). The deck strips, KEY
  rows and GRID tabs show the left side's deck first through `<DeckSideOrder>`, which
  keeps one widget per deck and moves the two the sides drive to the front.
- **Loop and Jump pad drawers**: chips next to Cue open the drawer on that deck's
  loop or jump pads. Each pad is a slot (`beatloop_padN_{toggle,activate,enabled}`,
  `beatlooproll_padN_activate`, `beatjump_padN_activate`) acting on
  `beatloop_padN_size` / signed `beatjump_padN_size`, stepped by `_size_up` /
  `_size_down` through 1/16, 1/8, 1/4, 1/3, 1/2, 1, 2, 3, 4, 8, 16, 32 and saved
  in `[BiteDJ],pad_ChannelN_beat{loop,jump}_K`. `<BeatPadButton>` paints the amount
  (jumps with a direction triangle) and hit-tests its own up / down arrows. The
  drawer's Reset lights while `beat{loop,jump}_pads_customized` and fires
  `beat{loop,jump}_pads_reset`. The DDJ-400 / FLX2 / FLX4 pads bind the slots, so the
  mapping decides the gesture and the DJ decides the amount.
- **Annotated cues**: a cue with a label (rekordbox exports one per PCO2 cue as its
  comment) is shown by it on the cue pads (up to two lines, shrinking to 11 px before
  eliding, through `WPushButton::paintText`), on the scrolling waveform and on the
  overview, instead of its slot name.
- **Vinyl / CDJ jog mode** toggle in the UI, with configurable vinyl brake. Brake
  deceleration is proportional to platter speed and decelerates to the speed of a
  playing track. Cues out-rank the brake. Brake settings are disabled while CDJ mode
  is active. Scratching now ends when play/pause is pressed.
- Jog wheel filter length is configurable via `[Controls],JogWheelFilterLength`; the
  default drops from 25 to 6 for more direct jog response.
- **Hot cues and memory cues separated**: looping hot cues actually loop, memory cues
  are exposed in the UI and auto-play on cue. Cue gating (gated vs. ungated) is
  user-configurable. Added a clear button on cue pads; cues clear from the UI
  immediately on Settings → Clear → Cues, without clearing Rekordbox-authored cues.
- **Memory cue controls**: Pioneer-style set / delete / prev / next navigation over a
  10-slot memory cue bank (stored in reserved hotcue slots, so the cue DB format is
  unchanged), mapped on the DDJ-400, FLX2 and FLX4. The hot cue bank grows to 16
  pads (rekordbox A–P).
- **Time mode**: tap the time display to switch between elapsed and remaining; the
  choice persists. Remaining is the default. The Play page shows REMAIN / TIME
  indicators, non-Play pages show track time in the deck header, and all deck times
  use tabular digits.
- **Beat grid editor**: a grid page in the Overview panel for nudging and stretching
  a deck's beat grid, with hold-to-repeat 10 ms / 0.01 BPM steps. "Set" is renamed
  "Align", and snaps the closest *downbeat* to the playhead, fixing the bar phase too
  (`[ChannelN],beats_translate_curpos_downbeat`); `beats_translate_curpos` keeps its
  stock meaning for mappings.
- Crossfader assignments lock while a deck is audible through the fader, for the
  Settings buttons, mappings and orientation buttons alike; a refused change posts a
  notification and the Xfader buttons grey out (`[BiteDJ],xfader_assign_enabled`).
- **Per-USB, per-deck samplers** (`SamplerDrive`, `WSamplerDrive`) — sampler decks are
  loaded and saved on a per-USB basis.
- Volume faders start at 0 instead of 100%.
- From upstream 2.5.7: the `EngineMixer` shutdown segfault is fixed; headphone and
  booth outputs mix down in mono mode and the booth buffer is cleared when nothing
  fills it; repeat holds in slip mode; `beatloop_size` no longer resets to 1/32; a
  hotcue can no longer land hours before the track start from a quantize race during
  load.
- Loop-in button blinks while a loop is being created.
- Jog-wheel rotation on the play tab zooms the waveform without holding shift; maximum
  waveform zoom increased 16×; white bars are removed from the waveform in proportion
  to zoom so they don't overwhelm it.
- Main waveform touch no longer seeks (`setSeekDisabled`).
- Key display highlights orange on change in the waveform overview.
- The waveform overview uses skin-defined hot cue labels.
- The scrolling waveform's beat lines are #999 and cover the middle 80%; downbeats
  keep the full height, are 2 px wide and carry an inward arrow at each end.
- The deck strip's overview draws the beat grid as 8 px ticks down from the top edge
  (beats grey, downbeats orange from `<BeatColor>` / `<BeatDownbeatColor>`), thinned
  by powers of two to stay at least 6 px apart, under the cue marks, and repaints
  when the grid changes. (1.0-4 drew full-height lines, which could bury the cues.)
- Overview cue labels sit on a solid chip of the cue's colour (`<SolidMarkLabels>`,
  on in BiteDJ) and hang right of their mark, hot cues along the top and memory cues
  along the bottom, so a long comment no longer covers the cue before it. Memory cues
  are labelled on the deck strip.

## Analysis

- Drop detection during beat analysis, with downbeats anchored on detected drops;
  later tuned to select a single anchor and align every downbeat off it, assuming
  constant 4/4 tempo.
- Analyzed BPM is reconciled with the BPM in file/library metadata.
- In-progress analysis is aborted for tracks on a drive being ejected, and cancelled
  on replace when a new track is loaded into the same deck — the new load takes
  precedence.
- Waveform analysis is no longer prevented by transient electrical issues.
- **Provisional grids**: on-load analysis publishes a grid after 30 s of analyzed
  audio and each time that doubles, so the grid shows while the track is still being
  analyzed. Provisional grids are tagged so an interrupted analysis is redone, and
  stay off the undo stack; if the DJ edits one, the final result keeps the edit and
  Undo restores the analyzed grid.

## Waveforms

- With Wave Follows → Trim off, filtered and stacked waveforms also stay at 70%
  inside the beat lines (they used to reach 140%).
- The waveform renderer skips rebuilding cue and loop mark images when its size has
  not changed, which happened every time the Play page was shown.
- **Sub-pixel scrolling** (`setSubPixelScrolling`, allshader widgets only): the
  scrolling waveform keeps its exact position while it moves instead of rounding to
  whole pixels, and snaps only once it stops, so a paused deck stays crisp. Zoomed
  out, most frames used to repeat the previous image and then jump (195 of 239 frames
  at zoom 40); none do now. RGB, Filtered and Stacked reduce columns on a grid fixed
  to the track and blend neighbouring columns by box-filter coverage
  (`allshader/subpixelscroll.h`), so the outline no longer crawls as it scrolls. Beat
  lines get per-pixel coverage alpha, and cue marks and mark ranges drop their
  rounding while scrolling. This also fixes columns drawn one pixel left of their
  beats.
- **Vertical waveforms** (Settings → General → Wave Horz | Vert,
  `[BiteDJ],vertical_waveforms`, off by default): one waveform column per deck, side
  by side, each topped by a two-line strip (deck, quantize and keylock; key and loop
  size). `WaveformOrientation` owns the control. A change rebuilds the skin through
  the same deferred reboot as daylight mode, and a playing deck keeps playing. The
  skin picks the layout with a fork `vertical_waveforms_src` attribute on
  `<Template>`; the `<Visual>` and its marks live in `waveform_visual.xml`, shared by
  both layouts.

## Effects

- Per-parameter manifest metadata exposed as ControlObjects, plus per-effect-slot
  quantize/triplet proxies and a raw-value alias per knob parameter.
- The FX pane shows **every parameter** of the loaded effect, with separate knob and
  button row templates, and drag-scrolls. The internal dry/wet row is hidden on skins
  with a unit Mix knob (`parameterN_is_mix`), keeping its value and Super linkage.
- `parameterN_beat_period` / `_beat_period_min` / `_beat_period_max` give Beats-typed
  parameters a common "period in beats" unit, converting to each effect's native
  encoding and reporting the value the engine actually clamped to.
- New **CFX Filter** effect.
- **CFX mode per deck** (a CFX button per deck on the FX page): each deck's FILTER
  knob acts as Filter, Crush (a bit crusher that deepens with travel, ahead of
  the filter) or Sweep (a band-pass that narrows and moves down to the left, up
  to the right). The mode is a button parameter of the CFX Filter effect,
  `[QuickEffectRack1_[ChannelN]_Effect1],button_parameter1`, so the mappings are
  unchanged and a controller mapping that addresses it follows the deck layer.
  Like keylock and quantize it is not saved: every deck starts on Filter.
  With four decks the row drops its label and uses short names (FLT / CRSH /
  SWP). An effect parameter that a saved preset does not mention (one added
  since) is now loaded instead of hidden, which is what lets existing installs
  see the new mode.
- **Smart CFX**, as on rekordbox (the SMART row on the FX page; SMART CFX on the
  DDJ-FLX4): one switch turns every deck's FILTER knob from its own CFX to one
  preset: Phantom Echo, Mobius Echo, Vaporize, Noise Chopper, Cyberjet or
  Twister. The knob is quiet at its centre and plays the preset
  toward either stop; switching off brings each deck's own CFX back. SHIFT +
  SMART CFX, or a tap on the preset name, steps the preset. Controls:
  `[SmartCFX],enabled`, `preset`, `next_preset`, `prev_preset`, `num_presets`;
  presets in `res/effects/smartcfx`. The preset is remembered; Smart CFX starts
  off. rekordbox's Reflect Echo is not there (it needs a reverse echo), nor
  Cyberpitch (Pitch Shift delays the deck even at no shift). Noise Chopper's
  noise comes from **CFX Noise**, which adds noise below the music's level and
  follows the channel fader; Crush, likewise, follows the fader instead of
  coarsening as it comes down.
- Per-effect parameters persist across BeatFX switches.
- FX pane split into FX and Pitch, with pitch up/down in the UI; later split again
  into Key vs. FX sub-panels, with tests for keyfx. Fixed slight row expansion when
  switching between the FX and KEY sub-panes.
- Fixed effect knob parameter changes to use `slotValueChanged`.
- `EffectSlot::setEnabled()` now reaches the DSP when called from code (e.g. the EQ
  bypass preference).
- A Beat FX effect picked for the first time loads at its manifest metaknob default,
  so DDJ-400 LEVEL/DEPTH works without SHIFT. Echo, Flanger, Reverb, Tremolo,
  Autopan, Bitcrusher and White Noise get audible defaults.
- Echo advances both read heads every frame, so repeats no longer smear.

## Controllers & MIDI

- **Soft takeover indicator** with a directional arrow (`SoftTakeoverIndicator`,
  `WSoftTakeoverIndicator`), suppressed below an 8% threshold. Soft takeover extended
  to all trim, EQ and channel-fader controls on the FLX4.
- New/updated mappings: DDJ-400, FLX2, the Deckshark virtual MIDI controller, and the
  Takeout box.
- FLX4/FLX2/DDJ-400: BEAT FX left/right step between buckets of quantized FX
  parameters rather than switching FX slots; buckets use the beat-period controls,
  so ⅛…4 land on the same beat length for every effect. Fixed the FLX4 FX enable
  button and channel 1 & 2 BEAT FX select. DDJ-400 Beat FX targets Effect1 directly
  (fixing FX channel buttons going dark when master was selected for FX). Top four
  beat-loop buttons changed from loops to rolls, and tempo range options widened.
- **CDJ-style browser navigation** on DDJ-400, FLX2 and FLX4: push encoder opens
  Browse from Play, Shift+push goes back from playlist to sidebar, loading a track
  returns to Play, Shift+Load toggles the browser.
- **MIDI auto-reconnect**: a controller that drops off the USB bus reconnects on its
  own. PortMidi host errors raise `Controller::deviceLost()` once per open; the
  controller is closed but stays enabled and its port is checked every 3 s. When it
  is back, the same setup a Rescan does runs again. The skin shows `<device> disconnected — reconnecting...`
  and `<device> reconnected`.
- **DDJ-FLX4 crossfader soft takeover**, like the channel faders. The FLX4 reports no
  positions at startup, so a crossfader parked at one end used to slam the software
  crossfader across on its first message and mute a deck.
- DDJ-400 / FLX4: **RELOOP/EXIT starts a 4 beat loop** when no loop exists, and exits
  or re-enters a loop as before otherwise.
- DDJ-400 / FLX2 / FLX4: the SHIFT+BEAT SYNC tempo range cycle starts at the 8%
  default instead of dropping to 6% on the first press. Releasing the jog always ends
  a scratch, also in loop adjust; SHIFT+LOOP IN/OUT without a loop no longer enters
  loop adjust and leaves the jog dead (a paren typo shared with upstream); switching
  to CDJ mode ends an active scratch.
- From upstream 2.5.7: `engine.brake()` works in reverse playback; the DDJ-400
  HEADPHONES MIXING knob is unmapped, since the hardware already blends cue and
  master; the MIDI learning wizard shows again.
- DDJ-400 / FLX4 FILTER knobs (`super1` on `[QuickEffectRack1_[ChannelN]]`) use soft
  takeover, so a deck switch no longer cuts the other decks' filters. Soft takeover
  set up by a script is enabled on all four decks.
- DDJ-400: VU meter output is clamped to 7 bits. `vu_meter * 150` sent loud levels as
  data bytes ≥ 0x80, which ALSA's sequencer drops silently while `mixxx.log` still
  shows them as outgoing, so the meters stayed dark after switching onto a loud deck.
  `midi.sendShortMsg` clamps its value byte too, for every mapping (the DDJ-FLX2 used
  the same scale).
- `Pm_Initialize` deferred and MIDI inputs deduplicated.
- Rescan automatically re-enables any valid controllers; fixed a crash when applying
  preferences after a controller appeared only on a post-startup rescan.
- Booth output hidden in sound preferences unless `[Deckshark],show_booth_output`.
- `DlgPrefControllers` disconnects by connection handle, and the controller list is
  cleared before its devices are deleted at shutdown.

## Recording

- **Recording to USB**, with a recording dot on the settings tab while active.
  Recording only ever goes to a USB drive: `startRecording()` refuses any directory
  that is not on a mounted removable drive, whatever started it (a controller mapping
  on `[Recording],toggle_recording` included), and says where to record from.
- Recordings are taken before the master graphic EQ on `[MasterOutput]`, so a take is
  flat whatever the Levels page EQ says. `RecordBypassesMasterEqTest` pins that
  ordering.
- Recording onto a drive that a playing deck is reading from is refused; if a track
  later starts playing from the recording drive, a one-time warning is shown.
- Encoder tell/seek/filelen are 64-bit, fixing WAV headers of takes past 2 GiB (and
  the `SEEK_END` sign in `EncoderWave`).
- `EngineRecord` detects write, seek, flush and encoder-init failures, finalizes what
  reached the drive and stops with an error. Errors and low-space warnings go to the
  notification strip, and an existing recording file name is never reused.
- The sidechain FIFO grows from 64k to 1M samples (~11.9 s) to ride out slow USB
  writes; `PageCacheLimiter` was removed, as its `sync_file_range` blocked and
  overflowed the recorder.

## Power

- Power-off from the UI, with a "shutting down" message.

## Tests

New test coverage added alongside the fork's features: `audiosourceshortread`,
`browsethread`, `characterpriority`, `contentdragscroller`, `driveplaying`,
`effectbeatperiod`, `eqmode`, `foldertreemodel`, `fscueoverridestore`,
`fshistorystore`, `fshistoryworker`, `fsmetaoverridestore`, `fssamplerbankstore`,
`highcontrast`, `hotcuecontrol` (memory cues), `keycontrol`, `librarycolumncontrol`,
`playedtracks`, `rekordboxanlz`, `relatedtracksearch`, `rotary`, `samplerdrive`,
`settingsgenerallayout`, `systemsettings`, `touchscrollfilter`, `waveformmarkset`,
`wcontrollerlist`, `wnumberpos`, `wpushbutton`, and `wusblist`. 1.0-5 adds
`FsAnalysisCacheImportTest` (import adopts analysis on the drive), PortMidiController
device loss, and the FLX4 crossfader message from a field report; upstream adds
`basetrackcache_test` and `colorpaletteeditormodel_test`. 1.0-6 adds
`beatpadcontrol`, `decklayer`, `decksideorder`, `recordbypassesmastereq` (with a
sweep of every master EQ band in both modes), `subpixelscroll`,
`waveformorientation`, `ConfigObjectTest.SessionOnlyKeys_*`,
`WaveformMarkSetTest.AnnotationReplacesSlotName`, a `MidiControllerTest` deck-layer
case, the four-deck filter takeover and crossfader Thru cases, and PWV5 / PWV3
waveform decoding in `rekordboxanlz`.

**Screenshot tests** (`bitedj-visual-test`, `ctest -L visual`): the whole app boots
offscreen at 800×480 and JSON scenarios are compared pixel-exactly against golden
PNGs in `src/test/visual`. `drives/rekordbox/make_fixture.py` writes `export.pdb` and
ANLZ fixtures for them, and `drives/history/make_fixture.py` writes the
`history.sqlite` fixture for the `history_loading` scenario. `rekordbox_key` and
`harmonic_match` reach their fixtures through a fake MEDIA drive rather than Quick
Links. 1.0-6 adds `system_reset`, `overview_cues`, `beat_pads`, `pane_heights`,
`annotated_cues` (a rekordbox stick with commented cues, loaded through the library
with a new `loadSelected` runner step), `four_decks` and `vertical_waveforms`.

## Misc

- Skins can mark the beat spin box read-only; `BindProperty` falls back to dynamic
  `QWidget::setProperty`; arbitrary sidebar entries can be hidden.
- `WLabel` supports optional tabular numbers.
- Slot loaded/unloaded log messages raised to INFO severity.
- Fork settings `shared_ptr`s are dropped before manager teardown.
- From upstream 2.5.7: FFmpeg, vinyl control, colour palette and preferences fixes,
  and new contributors in the About box.
- It will never be Christmas 2024 again.

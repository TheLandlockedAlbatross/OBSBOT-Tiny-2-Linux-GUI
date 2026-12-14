# OBSBOT Tiny 2 Linux GUI

An unofficial Qt 6 desktop client for the OBSBOT Tiny 2 webcam on Linux: live
preview, AI tracking on/off and framing, gimbal aim and hold-to-move, zoom,
field of view, sleep/wake, saved positions, and a settings panel for every
setting the camera reports (exposure, white balance, HDR, focus, gestures,
voice commands, the camera's own presets and start position, boot mode,
auto-sleep and more).

![Main view](docs/screenshots/main.png)

| Picture settings | Movement and presets |
|---|---|
| ![Picture settings](docs/screenshots/picture.png) | ![Movement](docs/screenshots/movement.png) |

Screenshots use the built-in simulated camera (`--fake-camera`).

What it is built around:

* **It never freezes.** Every camera call runs off the UI thread; drags are
  coalesced; the window is up before the camera is found; plug and unplug are
  followed live.
* **It shows what the camera says, not what was asked for.** A requested value
  looks pending until the camera reads it back, and a refusal is reported in
  plain words next to the control.
* **It never changes the camera behind your back.** Connecting only reads.
* **The gimbal cannot run away.** Hold-to-move only ever gives the camera a
  target a quarter of a second ahead, so if the app dies the camera stops.
* **It is tested.** 15 test programs against a simulated camera, a hardware
  smoke test, and coverage that counts every source file.

**This is specifically for the Tiny 2.** It was written for and tested on one
Tiny 2 (firmware 6.0.10.1) on Arch Linux under Wayland, and it ignores every
other model. See [Supported cameras](#supported-cameras) for what might carry
over to other OBSBOT models (untested guesses, no promises). Firmware update,
virtual camera and gamepad control are not included.

This project is not affiliated with or endorsed by OBSBOT (Remo Tech).

## Requirements

* Qt 6.4 or newer (Widgets, Multimedia, Network, Test), CMake 3.21 or newer, a C++17 compiler.
* The OBSBOT SDK for Linux (`libdev`, version 2.1.0). It is OBSBOT's
  proprietary library and is **not** included here or redistributable by this
  project: request it from OBSBOT. Unpack it so that `sdk/include/dev/devs.hpp`
  and `sdk/linux/x86_64-release/libdev.so` exist, either as `./sdk` in this
  checkout or anywhere else with `-DOBSBOT_SDK_DIR=/path/to/sdk`.
* Access to the camera's device nodes. On a systemd desktop the logged-in user
  already has it; no udev rule or `video` group is needed.

## Build and run

```sh
cmake -S . -B build && cmake --build build -j
./build/obsbot-gui
```

Without the SDK, `-DOBSBOT_WITH_SDK=OFF` builds an app that only drives the
simulated camera, which is enough to try the interface and run the tests:

```sh
cmake -S . -B build -DOBSBOT_WITH_SDK=OFF && cmake --build build -j
./build/obsbot-gui --fake-camera
```

Useful flags (`--help` lists all):

| Flag | What it does |
|---|---|
| `--fake-camera` | simulated camera and picture, no hardware needed |
| `--fake-state S` | `connected`, `manual`, `disconnected`, `searching`, `asleep`, `busy`, `error`, `settings-pending` (slow camera, HDR waiting), `settings-failures` (refusals, an error, a missing setting), `presets` (camera presets and a start position) |
| `--settings-page P[:KEY]` | open the settings panel on `picture`, `ai`, `movement` or `device`, scrolled to setting KEY (e.g. `picture:hdr`) |
| `--screenshot PNG --size WxH --delay MS` | render the window to a PNG and exit (use with `QT_QPA_PLATFORM=offscreen`) |
| `--no-preview` | start with the picture off (frees the video for other apps) |
| `--watch-stalls` | print any UI-thread stall over 60 ms, and the worst gap at exit |
| `--settings FILE` | use another settings file (default `~/.config/obsbot-gui/obsbot-gui.conf`; on first start, settings saved by older versions under `~/.config/obsbot-client/` are copied there) |

Only one instance runs against the real camera at a time (lock in `$XDG_RUNTIME_DIR`).

## Supported cameras

This app is built for the OBSBOT Tiny 2 and tested on exactly one camera: a
Tiny 2 (USB id 3564:fef8, firmware 6.0.10.1). No other model is supported.
If you plug in a different OBSBOT, the app ignores it and keeps saying that
no camera is connected.

Everything below about other models is an educated guess from the vendor
SDK headers, which mark each call with the product series it is for. None of
it has been tried on real hardware, and none of it is a promise. The image
settings (brightness, white balance, exposure, focus and so on) are standard
UVC controls, so they will probably work on any OBSBOT webcam once the app
can find its video device. Everything else goes through the vendor SDK and
depends on the model.

| Model | Expectation | Why |
|---|---|---|
| Tiny 2 | Works | The camera this app was written and tested on. |
| Tiny 2 Lite | Probably works with small changes | The SDK marks most calls this app uses for the "tiny2 series", which is probably the Tiny 2 and the Lite. It uses the same status block. It has a different USB id, and the headers do not say which Tiny 2 features the Lite lacks. |
| Tiny SE | Partly | The headers name the Tiny SE for the tracking modes, AI status fields and status block, but not for the gimbal, zoom, preset, voice or start-up calls. |
| Tiny 3, Tiny 3 Lite | Unknown | They are in the SDK's product list and share the status block. No call lists them as supported, and they add tracking and audio modes this app does not know. |
| Tiny, Tiny 4K | Partly | Zoom, field of view, sleep, presets and moving to a position are listed for them. Reading the gimbal position, stopping it, preset names, zone tracking, voice commands, setting the tracking mode and start-up mode are Tiny 2 only. Tracking uses a different call. |
| Meet, Meet 4K, Meet 2, Meet SE | Image settings only, at best | No gimbal call lists any Meet model. Framing works through separate Meet-only calls. Meet and Meet 4K report status in a different layout. |
| Tail Air, Tail 2, Tail 2S | Unlikely | They use a different status layout, different tracking modes and a separate call family for newer models. They are also network cameras, and this app turns off network discovery. |
| Me, HDMI box, NDI box | No | Not PTZ webcams. |

To try another model, these parts of the code would have to change:

* `src/sdk/SdkStatusMapping.cpp`: `isSupported()` accepts only `ObsbotProdTiny2`
  (and `tests/test_sdkmapping.cpp` checks that it refuses the Tiny 2 Lite).
* `src/core/UsbIdentity.h`: `kTiny2UsbId` ("3564:fef8") finds both the V4L2
  node for image settings (`V4l2Controls::findTiny2Node`) and the preview
  (`src/ui/PreviewSource.cpp`). Another model has another USB id.
* `src/sdk/SdkStatusMapping.cpp`: `applyTinyStatus()` always reads the Tiny
  part of the status block. Meet and Tail models fill a different part.
* `src/sdk/SdkStatusMapping.cpp`: `tiny2SdkCaps()` marks every SDK setting as
  supported. Another model needs its own list, so that missing features
  are hidden instead of failing.
* `src/core/CameraTypes.h` and `src/core/Controls.cpp`: zoom 1x to 4x,
  pan ±140°, tilt -90° to 55°, and the measured encodings in
  `src/sdk/SdkCalls.h` (gesture indices, voice bits) are Tiny 2 values.

If you own another OBSBOT model and try this, please open an issue with
the model, its USB id (`lsusb`), its firmware version and what did or did
not work. Reports like that are the only way this list can move from
guesses to facts.

## Keys

| Key | Action | Key | Action |
|---|---|---|---|
| T | tracking on/off | F | next framing |
| arrows | aim; hold to keep moving (Shift: bigger, faster) | C, Home | recentre |
| + / − | zoom | 0 | zoom 1× |
| A | auto-zoom on/off | V | next field of view |
| 1–4 | go to position | Ctrl+1–4 | save position |
| Shift+S | sleep / wake | S | wake |
| Ctrl+Z | undo the last save or preset change | P | preview on/off |
| M | mirror preview | ?, F1 | shortcut sheet (Esc closes) |
| Ctrl+, | settings panel open/closed | Esc | close sheet, then settings |

Tab moves between controls (white ring); inside a group of options the arrow
keys move between them. The aim pad moves the camera only when dragged
(Shift for fine steps); a double-click recentres. A tap on an arrow key or
arrow button is one step; held for 0.3 s it moves at a steady speed until it
is let go or the window loses focus. Nothing persistent has a bare-key shortcut.

## Settings panel

Where: a **Settings** button in the header (Ctrl+,) swaps the right-hand
cards for a panel with four pages, Picture, AI, Movement and Device; Done or
Esc swaps back. The picture stays in view the whole time, because most
settings change it. In a wide window the panel sits beside the picture; in a
narrow or tall tile it goes below a smaller picture and the Positions bar
steps aside. No dialogs: renaming happens in place, and changes stored in the
camera have Undo in the footer (and Ctrl+Z).

Why this shape: the main view stays as approved (tracking, aim, zoom and
positions are what people use every minute); the fifty-odd settings are
grouped by what they change, not by how the camera stores them, and each page
is short enough to scan. A side panel rather than a second window keeps it
one action away in a tiled window manager.

* Each row is built from the settings table (`Controls.cpp`): a switch, a
  row of options (three or fewer short choices), a list, or a slider with its
  value in the camera's units and a Reset to the camera's default. A new
  table row appears without UI code (`ControlPresentation` in
  `SettingControls.cpp` only adjusts the editor or adds a note).
* A row shows what the camera reports. A change is dashed and italic until
  confirmed; "Waiting 2 s" while the camera's 3 s HDR spacing holds it; a
  failure stays under the row in red words ("The camera kept face focus at
  On."). A setting that does nothing now says why ("Only used with manual
  exposure. Exposure is automatic now."). A setting the camera lacks reads
  "Not on this camera"; one it only reports reads "· read only".
* Sections whose values the camera keeps across unplugging are marked
  "Stored in the camera"; a change there has Undo in the footer (and Ctrl+Z).
  A camera Undo is dropped when that camera disconnects.
* Movement: a hold-to-move pad (speed grows with distance from the centre),
  the camera's three presets (Go, Save, Rename, Delete, each undoable) kept
  apart from the app's four Positions, and the start position (Go there, Set
  to current view, Reset; undoable).
* Zoom & view: a field of view is a crop the camera reports as zoom, so the
  card shows "Reads as 1.45× zoom" under 65°, and after a later zoom it shows
  "Zoomed in past 65°" or "Between 78° and 65°" instead of a view the picture
  no longer has.

## Colours

Red means the camera: solid red = tracking now (confirmed by the camera), a
red dashed outline = asked for and not confirmed yet, red text = something went
wrong. A selected option is a light grey fill, keyboard focus a white ring, and
the one thing to do in an overlay (Wake, Try again, Show preview) a white button.

## Behaviour worth knowing

* Connecting never changes the camera. The app only reads until you act.
* Every control shows what the camera reports. A value you just asked for is
  shown at once and marked pending ("Zooming…", "Switching…") until the
  camera confirms it; if the camera refuses or times out, the control returns
  to the camera's value and the footer says why in plain words.
* Aiming or recentring while tracking turns tracking off first (the AI would
  otherwise pull the gimbal straight back) and says so; T turns it back on.
* Single-person tracking (full body, upper body, close-up, …) only engages
  when the camera sees a person. Otherwise the Tiny 2 drops back to off within
  ~0.3 s; the app reports that instead of pretending. Group mode engages without one.
* The Tiny 2 does not report auto-zoom. Its field of view is a crop that it
  reports as zoom (measured): 78° reads as 1.15x and 65° as 1.45x, and a zoom
  request afterwards makes it report "no field of view" (shown as not
  reported). Choosing a field of view therefore shows the zoom it will read
  as at once, as pending. One state is not visible: a digital zoom set before
  86° is chosen stays in the picture (V4L2 `zoom_absolute`) while the status
  reads 1.00x.
* HDR switches are spaced at least 3 s apart by the worker: the camera reads
  back a quicker second switch and then undoes it (measured).
* Tilting a Tiny 2 more than ~70° down is its sleep gesture, so manual aim
  stops at 55° down.
* Directions were checked against the real picture: positive yaw turns toward
  the left of the unmirrored image, positive pitch looks down. The aim pad and
  arrow keys follow what you see (they account for the mirror setting).
* The Positions bar is stored by this app (pan, tilt, zoom in the settings
  file), not in the camera. The camera's own three preset slots and its
  start position are separate, in the core API below.
* A second launch raises the running window (local socket next to the
  instance lock) and exits. On Wayland it passes its `XDG_ACTIVATION_TOKEN`
  along so the compositor lets the running window take focus.
* Qt Multimedia's FFmpeg plugin is told to use no GPU video devices unless
  `QT_FFMPEG_DECODING_HW_DEVICE_TYPES` / `..._ENCODING_...` are set already:
  it otherwise loads CUDA, VA-API, LLVM and the GL drivers when the camera
  list is first read. Measured on this machine: 211 MB resident without, 118
  MB with. The preview decodes the camera's MJPEG on the CPU either way.

## Layout of the code

```
src/core   camera model, no SDK and no widgets
  CameraTypes      value types (CameraState, TrackMode, Fov, CameraPreset,
                   GimbalPosition, FailureKind), unit mappings
  Controls         the settings table: one row per setting (group, kind,
                   source, range, unit, choices, read-only, persistence)
  V4l2Controls     image settings via ioctl on the Tiny 2's own video node
                   (found by USB id 3564:fef8); opens and closes per call,
                   never starts a stream
  ICameraBackend   the seam: synchronous camera calls, worker thread only
  FakeBackend      simulated camera (tests, --fake-camera)
  Command          one request; Kind + channel
  CameraController worker-thread object: polls, runs commands, reports state
  CameraClient     UI-thread facade: coalescing, optimistic state, messages
  Coalescer        latest-wins, one in flight per channel
  PresetStore      saved positions in QSettings
src/sdk    SdkBackend (libdev), SdkStatusMapping (SDK structs -> CameraState),
           SdkCalls (which SDK call each setting/preset makes; templates
           tested against a recording device)
src/ui     Theme (single colour table + resources/theme.qss), MainWindow,
           Panels (Tracking, Aim, Zoom & view cards, Positions bar), AimPad,
           PreviewWidget, PreviewSource (capture + decode on their own threads),
           SettingsPanel (pages, camera presets, start position),
           SettingControls (one ControlRow per table row, ToggleSwitch,
           value formatting), Jog (hold-to-move: Jogger, JogPad)
src/app    main.cpp: flags, startup, orderly shutdown; AppSupport: instance
           lock and raise channel, stall watcher, software video default
```

Threads: UI; `camera-worker` (all SDK calls); `preview-capture` (QCamera);
`preview-convert` (JPEG decode and scaling). The UI thread only paints.

Adding a setting: add a row to the table in `Controls.cpp`; a V4L2 one also
needs its control id in `V4l2Controls::cid()`, an SDK one a case in
`SdkCalls.h` (and its read in `SdkStatusMapping`). Adding another camera
feature: add a `Command::Kind` (and its channel), a method on
`ICameraBackend` with implementations in `SdkBackend` and `FakeBackend`, a
case in `CameraController::run()`, a request method on `CameraClient` (with a
hold field if it should show pending state), and a control in `Panels.cpp`
or `SettingsPanel.cpp`.

## Tests and coverage

```sh
cd build && QT_QPA_PLATFORM=offscreen ctest --output-on-failure
cmake -S . -B build-cov -DOBSBOT_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug && cmake --build build-cov -j && cmake --build build-cov --target coverage
```

The coverage target runs the tests and summarises line and branch coverage
with gcov and `scripts/coverage.py` (gcovr and lcov are not needed; if gcovr is
on PATH a `coverage-html` target is added). Every file under `src/` counts,
including ones no test runs (`main.cpp`, and `SdkBackend.cpp`, which needs the
camera); the headline total leaves out the test doubles `FakeBackend` and
`FakePreviewSource`. Every test fails on an unexpected Qt warning.

`build/tests/hw_smoke [motion] [settings] [features] [killsafe]` drives the real camera.
motion: tracking off/group/human, aim, a coalesced drag, recentre, zoom,
sleep/wake. settings: every writable setting the camera reports is changed to
another valid value, read back and put back, then all are compared with the
start. features: gimbal speed, the dead-man stop, FOV read as zoom, a preset
in a free slot (save, rename, go, delete), the start position (set, then put
back exactly), and the camera's own digital zoom. Everything is restored.
killsafe (only when named) holds a move right at 20 °/s for 1.5 s from yaw 0
and exits on the spot with no stop: read the camera afterwards with `obsbot
status`; it should rest near yaw 30-35, not keep turning.
Register it with CTest via `-DOBSBOT_HW_TESTS=ON`.

## Feature matrix (Tiny 2, firmware 6.0.10.1)

"Read back": the app reads the value from the camera (not from what it
sent). "Persists": kept across a power cycle. Only boot mode, the start
position and the presets are designed to persist; replugging was not tested
for anything (it would cut a call), so the rest is "?". "HW": set, read back
and restored on the real camera by `hw_smoke` or the probes.

| Feature | Driven by | Range | Read back | Persists | HW |
|---|---|---|---|---|---|
| Brightness, contrast, saturation, hue, sharpness | V4L2 | 0..100 | y | ? | y |
| Automatic white balance | V4L2 | on/off | y | ? | y |
| White balance temperature (when auto is off) | V4L2 | 2000..10000 K, step 100 | y | ? | y |
| Exposure mode | V4L2 `auto_exposure` | auto / manual / aperture priority | y | ? | y |
| Shutter time (manual exposure) | V4L2 | 1..2500 ×100 µs | y | ? | y (probe) |
| Gain (manual exposure) | V4L2 | 1..64 | y | ? | y (probe) |
| Exposure compensation | V4L2 `backlight_compensation` | -9..9 (thirds) | y | ? | y |
| Lower frame rate in low light | V4L2 `exposure_dynamic_framerate` | on/off | y | ? | y |
| Anti-flicker | V4L2 `power_line_frequency` | off / 50 / 60 Hz ("auto" refused) | y | ? | y |
| Autofocus | V4L2 | on/off | y | ? | y |
| Focus position (autofocus off) | V4L2 | 0..100 | y | ? | y (probe) |
| HDR | SDK `cameraSetWdrR` | on/off, 3 s apart | y | ? | y |
| Face exposure | SDK `cameraSetFaceAER` | on/off | y | ? | y |
| Face focus | SDK `cameraSetFaceFocusR` | on/off | y | ? | partly: off held once, refused twice since |
| Mirror (in the camera) | SDK `cameraSetImageFlipHorizonU` | on/off | y | ? | y |
| Tracking style (the SDK's vertical tracking mode) | SDK `aiSetTrackingModeR` | standard / headroom / motion | y (AI status) | ? | y |
| Gestures: select, zoom, dynamic zoom, mirrored | SDK `aiSetGestureCtrlIndividualR` 0..3 | on/off | y | ? | y |
| Gesture zoom factor | none for Tiny 2 | read only, 2.0x | y | - | read |
| Hand side | none for Tiny 2 | read only | y | - | read |
| Zone tracking | SDK `aiSetZoneTrackStateR` | on/off | y | ? | y |
| Zone edges | SDK `aiSetLimitedZoneTrack*R` | yaw -120..120°, pitch -90..90° | y (slow, on connect) | ? | y |
| Zone auto-select | SDK | on/off | y | ? | y |
| Voice commands (7) | SDK `cameraSetAudioCtrlStateU` | on/off each | y | ? | y |
| Voice language | same | Chinese / English | y (~1-2 s) | ? | y |
| Voice zoom level | same | 0..100 % | y | ? | y |
| Reverse pan direction | SDK `aiSetGimbalYawDirReverseR` | on/off | y | ? | y |
| Hold-to-move + stop | SDK `gimbalSetSpeedPositionR` (look-ahead targets), `aiSetGimbalStop` | ±60 °/s, dead-man 600 ms | position | - | y |
| Camera presets (3 slots) | SDK `ai*GimbalPreset*R` | save, rename, go, delete | y | designed to | y |
| Start position | SDK `ai*GimbalBootPosR` | set, go, reset | y | designed to | y (reset not run) |
| Tracking at power-on | SDK `cameraSetBootModeU` | tracking modes | y | yes | y |
| Sleep when idle | SDK `cameraSetSuspendTimeU` | 0..32767 s | y | ? | y |
| Microphone while asleep | SDK | on/off | y | ? | y |
| Microphone auto gain | SDK | on/off | y | ? | y |
| Picture while asleep, mirrored | SDK `cameraSetResourceActionU` 0 / 2 | index, on/off | y | ? | y |
| Noise cancellation, status light, orientation, frame rate | no Tiny 2 setter | read only | y | - | read |
| Field of view | SDK `cameraSetFovU` | 86 / 78 / 65 | as zoom (see above) | ? | y |

Not driven: firmware update, factory reset, virtual camera, gamepad, device
name (Tail Air only), anti-flicker "auto" (refused), the limited-zone on/off
state (its getter fails with -1 on this firmware), the red/blue balance
controls (inactive on the node), V4L2 pan/tilt/zoom (the SDK drives those).

## API for the UI

Everything is on `CameraClient` (UI thread, never blocks) unless noted.
Values come back through `stateChanged()`; nothing is written on connect.

Settings (all of the matrix above, one generic API; `Control` and the table
in `Controls.h`):

* `ControlSpec controlSpec(Control)`: key, label, unit, group, kind
  (Toggle/Range/Choice), choices, default range, writable, persists.
  `controlsInGroup(ControlGroup::Image|Ai|Gimbal|Device)`, `allControls()`,
  `controlFromKey()`, `controlGroupLabel()`, `controlValueLabel(c, v)`,
  `governingControl(c)` (the automatic mode a setting depends on),
  `controlMinIntervalMs(c)`.
* `controlCaps(c)` → `ControlCaps{supported, readable, writable, min, max,
  step, def}` as the camera reports them; `isSupported(c)`, `isWritable(c)`,
  `canSetControl(c)` (connected, answering, writable).
* `controlWaitMs(c)`: while a change waits for the setting's minimum
  interval (HDR), how long until it is sent; 0 otherwise.
* `controlValue(c)` (shown: pending value while one is in flight),
  `deviceControlValue(c)` (what the camera reports), `isPending(c)`,
  `controlTakesEffect(c)` (false while its automatic mode is on).
* `setControl(c, value)`: clamped, snapped to the step, coalesced per
  setting. Signals: `controlConfirmed(c, value)`, `controlFailed(c,
  FailureKind, text)` with kind Error, Refused (the camera kept its value),
  Unsupported, Inactive (its automatic mode is on) or NotReady.
* State: `CameraState::caps`, `CameraState::controls` (optional per setting).

Gimbal:

* `setGimbalSpeed(yawDegPerS, pitchDegPerS)` (±60; renewed every 250 ms
  while held). The camera is never given a bare speed: the firmware runs one
  until told otherwise, with no dead-man of its own (measured: a killed
  `obsbot speed` left it turning to its end stop). Instead the worker reads
  the gimbal every 100 ms and sends a target 250 ms ahead at the held speed
  (`gimbalSetSpeedPositionR`, target plus reference speed; yaw within ±120
  there; `OBSBOT_HOLD_CALL=angle` uses `aiSetGimbalMotorAngleR` instead, at
  the camera's own speed). If the app is killed or the worker stalls, the
  camera arrives at the last target and rests: at most 0.25 s of travel,
  15° at full speed. Targets never go past 55° down. The worker stops the
  camera 600 ms after the last renewal, at
  55° down, when the tilt cannot be read during a downward move, and before
  it gives up on a camera that stopped answering; a downward move does not
  start within one guard period of the limit), `stopGimbal()`,
  `isGimbalMoving()`, signal `gimbalSpeedStopped(bool atLimit)`, after which
  the client stops renewing. Turns tracking off first, like aim. SIGHUP,
  SIGTERM and SIGINT close the app in order (the move is stopped).

Camera presets (the camera's own three slots; `kCameraPresetSlots`,
`kCameraPresetNameMax` = 63 UTF-8 bytes):

* `cameraPresets()` → `QList<CameraPreset{id, name, position{yaw, pitch,
  zoom}}>`, `cameraPresetsKnown()`, `freeCameraPresetSlot()` (-1 if full).
* `saveCameraPreset(slot, name)` (current view), `renameCameraPreset(slot,
  name)`, `deleteCameraPreset(slot)`, `gotoCameraPreset(slot)` (turns
  tracking off first). Pending through `isPending(FieldPresets)`.
  `restoreCameraPreset(CameraPreset)` writes a slot back exactly as it was
  (name and position), for Undo.

Start position:

* `bootPosition()` → `optional<GimbalPosition>`, `setBootPositionHere()`,
  `setBootPosition(GimbalPosition)`, `gotoBootPosition()`,
  `resetBootPosition()`. Pending through `isPending(FieldBootPosition)`.

Other:

* `Field` gains `FieldPresets`, `FieldBootPosition`. Signal `fieldFailed(Field,
  FailureKind, text)` for every field (mode, zoom, FOV, aim, run, auto-zoom,
  presets, start position), alongside the existing `message()`.
* `canControl()` is false while the camera is not answering, and requests
  made then are not sent.
* `setFov()` shows the zoom the camera will report (`zoomForFov()`), pending.
* `DeviceInfo::name` (the camera's name, e.g. `OBSBOT_XXXXXXXXXXXXXX`).
* `app::InstanceChannel`, `app::raiseWindow()`, `app::preferSoftwareVideo()`
  (`src/app/AppSupport.h`).

## Credits

[batatrax/obsbot-linux](https://github.com/batatrax/obsbot-linux) was the
reference for which OBSBOT SDK calls work on Linux with Tiny-series cameras.
This client shares no code with it and has a different design.

## License

Copyright (C) 2026 The Landlocked Albatross.

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version. It comes with no warranty. See [LICENSE](LICENSE).

Additional permission under GNU GPL version 3 section 7: if you modify this
program, or any covered work, by linking or combining it with the OBSBOT SDK
(`libdev`) or a modified version of that library, the licensors of this
program grant you additional permission to convey the resulting work. The
OBSBOT SDK itself is not covered by this license and remains under OBSBOT's
own terms.

# obsbot-client

A Qt 6 desktop client for the OBSBOT Tiny 2 webcam on Linux: live preview,
tracking on/off and framing, gimbal aim, zoom, auto-zoom, field of view,
sleep/wake, and four saved positions. Red-and-black theme. English UI.

## Build and run

```sh
cmake -S . -B build && cmake --build build -j
./build/obsbot-client
```

The vendor SDK is used from `../obsbot-linux/sdk` (override with
`-DOBSBOT_SDK_DIR=...`). `-DOBSBOT_WITH_SDK=OFF` builds a fake-camera-only app.

Useful flags (`--help` lists all):

| Flag | What it does |
|---|---|
| `--fake-camera` | simulated camera and picture, no hardware needed |
| `--fake-state S` | `connected`, `manual`, `disconnected`, `searching`, `asleep`, `busy`, `error` |
| `--screenshot PNG --size WxH --delay MS` | render the window to a PNG and exit (use with `QT_QPA_PLATFORM=offscreen`) |
| `--no-preview` | start with the picture off (frees the video for other apps) |
| `--watch-stalls` | print any UI-thread stall over 60 ms, and the worst gap at exit |
| `--settings FILE` | use another settings file (default `~/.config/obsbot-client/obsbot-client.conf`) |

Only one instance runs against the real camera at a time (lock in `$XDG_RUNTIME_DIR`).

## Keys

| Key | Action | Key | Action |
|---|---|---|---|
| T | tracking on/off | F | next framing |
| arrows | aim (Shift: 10° steps) | C, Home | recentre |
| + / − | zoom | 0 | zoom 1× |
| A | auto-zoom on/off | V | next field of view |
| 1–4 | go to position | Ctrl+1–4 | save position |
| Shift+S | sleep / wake | S | wake |
| Ctrl+Z | undo the last save | P | preview on/off |
| M | mirror preview | ?, F1 | shortcut sheet (Esc closes) |

Tab moves between controls (white ring); inside a group of options the arrow
keys move between them. The aim pad moves the camera only when dragged
(Shift for fine steps); a double-click recentres.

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
* The Tiny 2 does not report auto-zoom, and reports field of view only in
  some modes. When it does not, the control says "Not reported" until you
  set it, then "Set by this app".
* Tilting a Tiny 2 more than ~70° down is its sleep gesture, so manual aim
  stops at 55° down.
* Directions were checked against the real picture: positive yaw turns toward
  the left of the unmirrored image, positive pitch looks down. The aim pad and
  arrow keys follow what you see (they account for the mirror setting).
* Positions are stored by this app (pan, tilt, zoom in the settings file), not
  in the camera, so saving one changes nothing on the device.

## Layout of the code

```
src/core   camera model, no SDK and no widgets
  CameraTypes      value types (CameraState, TrackMode, Fov), unit mappings
  ICameraBackend   the seam: synchronous camera calls, worker thread only
  FakeBackend      simulated camera (tests, --fake-camera)
  Command          one request; Kind + channel
  CameraController worker-thread object: polls, runs commands, reports state
  CameraClient     UI-thread facade: coalescing, optimistic state, messages
  Coalescer        latest-wins, one in flight per channel
  PresetStore      saved positions in QSettings
src/sdk    SdkBackend (libdev) and SdkStatusMapping (SDK structs -> CameraState)
src/ui     Theme (single colour table + resources/theme.qss), MainWindow,
           Panels (Tracking, Aim, Zoom & view cards, Positions bar), AimPad,
           PreviewWidget, PreviewSource (capture + decode on their own threads)
src/app    main.cpp: flags, startup, orderly shutdown
```

Threads: UI; `camera-worker` (all SDK calls); `preview-capture` (QCamera);
`preview-convert` (JPEG decode and scaling). The UI thread only paints.

Adding a camera feature: add a `Command::Kind` (and its channel), a method on
`ICameraBackend` with implementations in `SdkBackend` and `FakeBackend`, a
case in `CameraController::run()`, a request method on `CameraClient` (with a
hold field if it should show pending state), and a control in `Panels.cpp`.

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

`build/tests/hw_smoke` drives the real camera (tracking off/group/human,
aim, a coalesced drag, recentre, zoom, sleep/wake) and puts tracking mode, pan,
tilt, zoom and sleep state back. It does not touch boot mode, auto-sleep, field of view or auto-zoom.
Register it with CTest via `-DOBSBOT_HW_TESTS=ON`.

## Not in phase 1

Firmware update, virtual camera, gamepad, image settings (exposure, white
balance, focus, HDR, anti-flicker), gesture and voice control, hand-tracking
and zone settings, the camera's own preset slots, boot mode and auto-sleep,
sleep background images, tray icon.

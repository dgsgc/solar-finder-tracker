# SolarFinder firmware

Arduino firmware for SFT, the Solar system Finder & Tracker, on an ESP32-S3 camera board with PSRAM (OV2640 camera,
16 mm M12 lens). How to build, fit and use the finder: https://astroimagingtools.com/solar-finder-tracker/

## How it works
1. **Find:** it reads the site and time from the mount (the ASIAIR, the ASCOM driver or INDI), works out
   where the Sun is (`SunPos.h`), slews there and searches around it if the Sun isn't in view.
2. **Calibrate:** two short test slews show how the picture moves with each axis, so the camera can sit
   any way round on the scope. After a meridian flip it calibrates again.
3. **Centre and hold:** it puts the Sun on the target saved by the first-time main-camera check, then holds
   it there with the mount on solar tracking, and moves it back only when the Sun leaves a 5' area round the target.
4. **Main-camera check (first time):** the user answers whether the Sun is in the main camera's picture, or,
   with an ASIAIR, the finder reads the saved Preview's thumbnail from the ASIAIR's file share.

The Moon and planets work the same way, with both solar filters off. The finder refuses them until the Sun has set (planets:
until it's 6° down). The Moon is centred and held; a planet is centred, then left on sidereal tracking. After any power loss,
**Find the Sun** asks for both solar filters again.

The mount routes (`docs/mount-modes.md`): ASIAIR (its mount commands on port 4400), PC (ASCOM Alpaca,
through ASCOM Remote; `docs/pc-setup.md`) and INDI (port 7624; `docs/indi-mode.md`).

## Build
```bash
arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB" .
```
Use `PSRAM=enabled` instead of `opi` for a board with quad PSRAM. Release images: `tools/build_release.sh`.
Updates also go over Wi-Fi: the finder's page, Settings → Advanced (the `-app.bin` image).

The finder's own Wi-Fi defaults to `SolarFinder` / `solarfinder`. To change it, copy `secrets.example.h` to
`secrets.h` (ignored by git). Never put home Wi-Fi details in the sources: the finder joins your Wi-Fi from
its page and keeps the details in its own flash.

## Source files
| File | What |
|---|---|
| `SolarFinder.ino` | States, calibration, centring and holding, the web server, serial commands |
| `Config.h` | Version, board pins, frame sizes, optics, timing, types |
| `Camera.ino`, `SunDetect.*` | Camera start-up and exposure, finding the Sun's disc (on core 0 with PSRAM) |
| `SunPos.h` | The Sun's position from the date, time and site |
| `Mount.ino`, `AlpacaParse.h` | PC mode (ASCOM Alpaca), the Wi-Fi link and the shared mount logic |
| `MountAir.ino`, `MountAirShoot.ino` | ASIAIR mode (port 4400), and taking a Preview from the finder with the user's own key |
| `MountIndi.ino`, `IndiParse.h` | INDI mode (port 7624) |
| `Improv.ino`, `ImprovPacket.h` | Wi-Fi setup over the USB lead (`tools/wifi_setup.py`) |
| `Ble.ino` | The same over Bluetooth, for the phone app: only until the finder has joined a Wi-Fi network |
| `QuickServer.h` | The web server, without its long waits on idle or slow phones |
| `WebGuard.h` | Ignores commands sent by other websites |
| `SkyBody.h`, `MoonPos.h`, `MoonLimb.*`, `PlanetPos.h`, `PointFind.*`, `NightBench.ino` and the star and planet tables | The Moon and planets. `NIGHT_TEST` 1 adds camera bench commands |
| `Scan.ino` | Setup helpers: the Wi-Fi list and the search for the mount on the network |
| `MainCam.ino`, `MainView.*` | The main-camera check and what a sub shows |
| `Thumbs.ino`, `SmbMini.*` | Reading the ASIAIR's saved Preview thumbnails over its file share (a small SMB2 guest reader) |
| `IconPng.h` | The page's Home Screen icon, made by `tools/make_icon.py` |
| `Page.h`, `PageGz.h` | The phone page (HTML, CSS and script), and the same page compressed: run `tools/pack_page.py` after every change to `Page.h` |
| `Controls.ino` | The status light (the board's RGB light) |
| `Factory.ino` | A per-unit check over USB serial |

## Serial commands (USB, 115200)
`status`, `net` (the Wi-Fi link), `factory` (the unit check).

## If you use another camera board
`initCamera()` drives the camera's clock pin as gently as it goes. At the usual strength that clock drowns the
board's own Wi-Fi, and the page takes seconds to open. Keep that line, and check the Wi-Fi with the camera running.

## Test on a computer
`tools/sim/run.sh` compiles this firmware unchanged (apart from the network scans) against a pretend mount,
camera and Sun, and runs 133 scenarios. See `tools/sim/README.md`.

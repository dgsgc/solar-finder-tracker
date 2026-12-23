# Solar Finder & Tracker (SFT)

A small camera on your scope that finds the Sun, centres it in your main camera and keeps it there all
session. It steers your GoTo mount over Wi-Fi, through the ASIAIR, an INDI rig (StellarMate, Astroberry,
Ekos) or the ASCOM driver on a Windows PC, and runs from its own page in your phone's browser.

**Project page, build guide and user guide: https://astroimagingtools.com/solar-finder-tracker/**
(the firmware installs from the build guide in Chrome or Edge, with no Arduino IDE).

> **Sun safety.** Keep certified ISO 12312-2 solar film over the front of the finder's lens at all times,
> and a proper solar filter on the main scope. Never look at the Sun through the rig. The finder only
> steers the mount: it doesn't make anything safe to look through.

## What's here
| Folder | What |
|---|---|
| `SolarFinder/` | The firmware (Arduino, ESP32-S3 camera board with PSRAM). Notes: [SolarFinder/README.md](SolarFinder/README.md) |
| `lib/st4/` | ST-4 guide-pulse library (used only by builds with ST-4 relays) |
| `cad/print/` | The printed case: STL files, print notes, the film fitting and a 3D view (CC BY-NC 4.0) |
| `tools/sim/` | Runs the firmware on a computer against a pretend mount, camera and Sun: 132 scenarios |
| `tools/voice/` | The optional voice: phrases, the microSD files and how they're made |
| `tools/` | Pretend ASIAIR and Alpaca servers, mount and protocol checks, the page preview, the release build |
| `docs/` | Notes on the mount routes: [mount-modes.md](docs/mount-modes.md), [pc-setup.md](docs/pc-setup.md), [indi-mode.md](docs/indi-mode.md) |

## Build the firmware yourself
Arduino IDE 2 (or arduino-cli) with the esp32 boards package, then:
```bash
arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB" --libraries lib SolarFinder
```
`tools/build_release.sh` makes the four images and the manifest the web installer uses. The finder's own
Wi-Fi is `SolarFinder` / `solarfinder`; to change it, copy `SolarFinder/secrets.example.h` to
`SolarFinder/secrets.h` (ignored by git). Everything else is set on the phone.

## Test without hardware
```bash
tools/sim/run.sh            # all scenarios (about 15 minutes)
tools/sim/run.sh air-basic -v
```
See [tools/sim/README.md](tools/sim/README.md).

## Status
Version 0.9.5, in testing with a small group. New in 0.9.5: a rebuilt phone page, alt-az mounts, Wi-Fi setup over the
USB lead (`tools/wifi_setup.py`), and fixes from the first full session on the real Sun. The new page, alt-az and those
fixes have passed the simulator but have not been tried on the real Sun yet. Code for the Moon and planets is in the
source but switched off (`NIGHT_TEST` in `Config.h`) until it has been tried on the sky.
 It has found the Sun and driven a real mount through an
ASIAIR; the PC (ASCOM) and INDI routes have been tried against simulators and mount drivers, not yet from
the finder on a real mount. Feedback: the form on the project page.

## Licences
- Firmware and tools: MIT ([LICENSE](LICENSE)).
- The printed case (`cad/print/`): CC BY-NC 4.0 ([cad/print/LICENSE.txt](cad/print/LICENSE.txt)).
- The spoken phrases (`tools/voice/sd/mp3/`): Piper's "alba" voice, CC BY 4.0, credit in
  [tools/voice/README-SD.txt](tools/voice/README-SD.txt).
- Parts by others built into the firmware and used by the 3D view: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

Not made by or connected with ZWO, ASCOM, INDI or the N.I.N.A. project. The ASIAIR's Preview and Save
can use a key from your own copy of the ASIAIR app, uploaded to the finder's page; no key is included here.

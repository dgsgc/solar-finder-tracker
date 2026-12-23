# Third-party notices

The Solar Finder & Tracker's own code is MIT (see [LICENSE](LICENSE)). The firmware files (`.bin`) are
built with the parts below, which keep their own licences. Each one's source and full licence text is at
the link given.

## Built into the firmware
| Part | Version used for 0.9.5 | Licence | Source |
|---|---|---|---|
| Arduino core for the ESP32 (arduino-esp32) | 3.3.2 | LGPL-2.1-or-later | https://github.com/espressif/arduino-esp32 |
| ESP-IDF (Espressif's framework, built into the core above), including lwIP, FreeRTOS, mbed TLS and miniz | as shipped with arduino-esp32 3.3.2 | Apache-2.0 (lwIP: BSD-3-Clause; FreeRTOS: MIT; mbed TLS: Apache-2.0; miniz: MIT) | https://github.com/espressif/esp-idf |
| esp32-camera (camera driver and JPEG conversion) | as shipped with arduino-esp32 3.3.2 | Apache-2.0 | https://github.com/espressif/esp32-camera |
| U8g2 (small OLED display) | 2.36.19 | BSD-2-Clause | https://github.com/olikraus/u8g2 |
| GFX Library for Arduino (Arduino_GFX, display) | 1.6.3 | BSD-3-Clause | https://github.com/moononournation/Arduino_GFX |

The Arduino core is LGPL-2.1: you can rebuild the firmware with your own changed copy of it from this
repository's source (see `SolarFinder/README.md` and `tools/build_release.sh`).

## Used by the 3D view
| Part | Version | Licence | Source |
|---|---|---|---|
| three.js and its OrbitControls | 0.147.0 (loaded from jsDelivr) | MIT | https://github.com/mrdoob/three.js |

## Other content
- Star positions: Yale Bright Star Catalogue, 5th revised edition (Hoffleit & Warren 1991, CDS V/50). Planet and Moon
  series: VSOP87 and ELP-2000/82 in the shortened forms in Meeus, "Astronomical Algorithms".
- Spoken phrases: Piper's "alba" voice, CC BY 4.0; credit in [tools/voice/README-SD.txt](tools/voice/README-SD.txt).
  The pilot's "Locked on" uses Piper's "mike" voice (CC0).
- Printed case: CC BY-NC 4.0 ([cad/print/LICENSE.txt](cad/print/LICENSE.txt)).

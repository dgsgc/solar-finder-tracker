#pragma once
// Solar finder configuration: pins, camera, optics and the types shared by the sketch.
// Hardware: ESP32-S3 camera board (N16R8, 8 MB octal PSRAM) + OV2640 with a 16 mm M12 lens behind solar film.

#include <Arduino.h>
#include "esp_camera.h"

// Build stamp shown on the page, so you can see an update took.
#define FW_VERSION "0.9.9"  // the release number (tools/build_release.sh); 0.x until the first sale
// The Moon and planets: on since 0.9.7. 0 hides them on the page and refuses planets.
#ifndef MOON_PLANETS
#define MOON_PLANETS 1
#endif
// First set-up over Bluetooth (Ble.ino), for the phone app: on since 0.9.8. 0 leaves it out.
#ifndef BLE_SETUP
#define BLE_SETUP 1
#endif
// The night camera bench commands (NightBench.ino): never in a release (tools/build_release.sh sets 0).
#ifndef NIGHT_TEST
#define NIGHT_TEST 0
#endif
#define FW_BUILD FW_VERSION " (" __DATE__ " " __TIME__ ")"

// ================= Board =================
// ESP32-S3 camera board: FQBN esp32:esp32:esp32s3 with PSRAM=opi, USB CDC on boot. The ESP32-CAM build, the case screens, the
// knob, the buzzer and the ST-4 relays were taken out on 25 Dec 2026 (the last version with them: 0.9.5).
#if !defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(SFT_SIM)
#error "Choose the ESP32-S3 board (esp32:esp32:esp32s3, PSRAM: OPI)"
#endif
#define BOARD_NAME "ESP32-S3"

// Checked on the board 7 Dec 2026 (ESP32-S3, 8 MB octal PSRAM, 16 MB flash, two USB-C, LEDs ON / TX / RX /
// IO2 / RGB on 48): the camera uses the common "ESP32-S3-EYE" / Freenove layout.
// Rules: clear of the camera, of 35-37 (octal PSRAM), of 19/20 (USB), of 43/44 (the board's USB-UART
// chip) and of the strapping pins 0, 3, 45 and 46 (nothing may hold one at boot). GPIO2 has the board's
// blue LED.
constexpr int PIN_LIGHT      = 48;  // the board's own RGB LED (WS2812), the status light (7 Dec 2026)
constexpr int LIGHT_LEVEL    = 255; // 0..255: full, to show through the case past the board's green power LED (8 Dec 2026; 24 was too dim)

constexpr int CAM_XCLK = 15, CAM_SIOD = 4, CAM_SIOC = 5;
constexpr int CAM_Y9 = 16, CAM_Y8 = 17, CAM_Y7 = 18, CAM_Y6 = 12, CAM_Y5 = 10;
constexpr int CAM_Y4 = 8, CAM_Y3 = 9, CAM_Y2 = 11, CAM_VSYNC = 6, CAM_HREF = 7, CAM_PCLK = 13;

// ---------------- Frame and optics ----------------
// Grayscale frames. The size is a setting (the page's Camera section), kept with the board: QVGA
// (320 x 240) without PSRAM, up to SXGA (1280 x 1024) with it. With the 16 mm lens (15.2 mm measured)
// the Sun is ~13 px across at 320 and ~51 px at 1280.
struct FrameOption { framesize_t size; int w, h; const char* name; };
constexpr FrameOption FRAME_OPTIONS[] = {
  {FRAMESIZE_QVGA, 320, 240, "320x240"},
  {FRAMESIZE_VGA, 640, 480, "640x480"},
  {FRAMESIZE_SVGA, 800, 600, "800x600"},
  {FRAMESIZE_XGA, 1024, 768, "1024x768"},
  {FRAMESIZE_SXGA, 1280, 1024, "1280x1024"},
};
constexpr int FRAME_OPTION_N = sizeof(FRAME_OPTIONS) / sizeof(FRAME_OPTIONS[0]);
constexpr int FRAME_DEFAULT_PSRAM = 2;  // 800x600: S3 tests 7 Dec 2026, 6.2 frames/s at XCLK 20 MHz, 1.0′ a pixel (16 mm)
// Output frames are scaled from the whole sensor width: OV2640 1600 px x 2.2 um, OV5640 2592 px x 1.4 um.
// The firmware picks the width from the sensor it finds (both are supported by the camera library).
constexpr float SENSOR_WIDTH_MM = 3.52f;          // OV2640
constexpr float SENSOR_WIDTH_OV5640_MM = 3.63f;   // OV5640
constexpr float SUN_DIAMETER_RAD = 0.00931f;  // 0.533 degrees
constexpr float SIDEREAL_ARCSEC_PER_S = 15.04f;

// ---------------- Timing limits ----------------
constexpr uint32_t MIN_PULSE_MS     = 20;      // shorter corrections are skipped
constexpr uint32_t PREVIEW_EVERY_MS = 150;     // idle frame interval for the live view

// ---------------- Watching for the sun and taking over (docs/mount-modes.md) ----------------
constexpr float    STILL_PX        = 1.5f;     // the sun counts as still while it stays this close...
constexpr uint32_t STILL_MS        = 3000;     // ...for this long: the mount has stopped, take over
constexpr uint32_t WAIT_TIMEOUT_MS = 600000;   // give up waiting for the sun after 10 min
// Once centred, the mount's own tracking does the work (owner, 27 Dec 2026): it's only moved back to the middle when
// the Sun or Moon has left this area, in HOLD_OUT_READS readings in a row. Partly covered by branches, its measured
// middle wanders by up to 3', so then the area is twice as big. The Sun is about 32' across.
constexpr float    HOLD_AREA_ARCMIN = 5.0f;
constexpr int      HOLD_OUT_READS   = 4;
// A planet once centred: the mount is left alone while it's inside this area, and moved back to the middle once when it has
// been outside in WATCH_OUT_READS readings in a row. Smaller in a narrow main camera picture:
// never more than 1/WATCH_FIELD_SHARE of its shorter side. The settings: off, normal, close (a small video window).
constexpr float    WATCH_ARCMIN       = 10.0f;
constexpr float    WATCH_CLOSE_ARCMIN = 3.0f;
constexpr float    WATCH_MIN_ARCMIN   = 2.0f;   // single readings wander by half an arcminute
constexpr float    WATCH_FIELD_SHARE  = 8.0f;
constexpr int      WATCH_OUT_READS    = 8;
constexpr uint32_t WATCH_JUMP_MS      = 60000;  // somewhere else for this long: moved by someone, so stop watching
constexpr float    JUMP_PX         = 10.0f;    // a move this much bigger than our own pulses = someone slewed

// ---------------- PC mode (ASCOM Alpaca) ----------------
constexpr float    FIND_STEP_DEG   = 6.5f;     // search spiral spacing (field is ~13 x 10 deg)
constexpr int      FIND_RINGS      = 3;        // rings of the spiral: +-19.5 deg, 48 slews
constexpr float    MIN_SUN_ALT_DEG = 5.0f;     // won't slew to a sun lower than this
constexpr float    CAL_SLEW_DEG    = 0.5f;     // calibration test slews (~12 px at 16 mm)
constexpr float    SLEW_CORR_PX    = 8.0f;     // centring errors above this are fixed with a slew
constexpr float    PC_SLEW_MIN_PX  = 3.0f;     // PC mode: ...and errors above this too (above seeing jitter), if pulses would take longer than
constexpr float    PC_SLEW_IF_PULSE_S = 20.0f; // ...this many seconds (a slow guide rate)
constexpr uint32_t PC_MAX_PULSE_MS = 2000;     // longest Alpaca pulse guide (some drivers block during it)
constexpr uint32_t SLEW_SETTLE_MS  = 1500;     // wait after a slew before looking
constexpr uint32_t SLEW_TIMEOUT_MS = 180000;   // a slew taking longer than this is aborted
constexpr float SLEW_LAND_MAX_DEG  = 1.0f;     // a slew that ends further than this from its target: the driver didn't move
constexpr uint32_t PC_TRACK_CHECK_MS = 20000; // while holding in PC mode: how often to check the driver is still tracking
constexpr uint16_t INDI_PORT       = 7624;     // INDI mode: the INDI server's port (or host:port on the page)
constexpr uint16_t AIR_PORT        = 4400;     // ASIAIR mode: the ASIAIR's guiding port, which takes mount commands
constexpr float    AIR_CAL_MOVE_PX = 4.0f;     // ASIAIR mode: test moves run until the Sun has moved this far...
constexpr uint32_t AIR_CAL_MOVE_MAX_MS = 60000; // ...or for this long: they measure the move speed
constexpr uint32_t AIR_MOVE_GRACE_MS = 1500;   // ASIAIR mode: a move still running this long past its time is stopped
// PC mode: a check that guide pulses move the mount (the ZWO AM driver accepted them but didn't move, 6 Dec 2026).
constexpr float    PC_PULSE_TEST_PX = 1.5f;    // chained pulses east until the Sun has moved this far...
constexpr uint32_t PC_PULSE_TEST_MAX_MS = 45000; // ...or for this long; under 30% of the expected move: use MoveAxis
constexpr float    PC_MOVEAXIS_X = 2.0f;       // MoveAxis rate for holding, x sidereal (measured by test moves)

// ---------------- Types (kept in a header so Arduino's prototype generator sees them) ----------------
constexpr uint32_t SETTINGS_VERSION = 1;
struct Settings {
  uint32_t version      = SETTINGS_VERSION;
  float    focalMm      = 16.0f;   // finder lens focal length
  int      aec          = 100;     // manual exposure, 1..1200 (OV2640 lines)
  int      gain         = 0;       // manual gain, 0..30
  bool     autoExp      = true;    // nudge exposure to keep the disk just below saturation
  float    deadzonePx   = 0.5f;    // centred when the error is within this
  float    aggression   = 0.7f;    // fraction of the measured error corrected per step
  bool     hold         = true;    // keep guiding after centring (false = stop once centred)
  uint32_t settleMs     = 1000;    // wait after a pulse before measuring
  uint32_t guideEveryMs = 2000;    // re-check interval while centred
  uint32_t maxCorrMs    = 10000;   // longest single correction pulse
  uint32_t lostTimeoutMs = 60000;  // stop if the sun stays lost this long
  float    calTargetPx  = 4.0f;    // no longer used (ST-4); kept so saved settings still load
  uint32_t calChunkMs   = 3000;    // no longer used (ST-4); kept so saved settings still load
  float    targetX      = -1;      // -1 = frame centre
  float    targetY      = -1;
};

constexpr uint32_t CALIB_VERSION = 2;
struct Calibration {
  uint32_t version = CALIB_VERSION;
  bool  valid = false;
  int   frameW = 0;
  // Image motion in px per second of a "+" pulse, per axis. RA+ = west, DEC+ = north (as on a guide port).
  float raX = 0, raY = 0, decX = 0, decY = 0;
  // Speed in px/s of "-" pulses (direction assumed opposite to "+").
  float raMinusRate = 0, decMinusRate = 0;
  uint8_t drive = 0;     // Drive it was made with
  int8_t  pier = -1;     // PC mode: side of pier when made (0 east, 1 west, -1 unknown)
  // PC mode only: image motion in px per arcsec of pointing moved east and north (from test slews).
  float eX = 0, eY = 0, nX = 0, nY = 0;
};

// How the finder moves the mount (docs/mount-modes.md).
//   ALPACA: PC mode. ASCOM Alpaca requests to the PC's mount driver over WiFi: finds the sun itself.
//   ASIAIR: the same, through the ASIAIR's port 4400 (MountAir.ino).
//   INDI:   the same, through an INDI server: StellarMate, Astroberry, KStars/Ekos (MountIndi.ino).
// 0 was ST-4 relays: saved settings that still say so become ASIAIR (pcLoad).
enum class Drive : uint8_t { ALPACA = 1, ASIAIR = 2, INDI = 3 };

// PC mode settings, kept apart from Settings so changing them never resets the target.
constexpr uint32_t PC_CONFIG_VERSION = 1;
struct PcConfig {
  uint32_t version = PC_CONFIG_VERSION;
  uint8_t  drive = 2;        // Drive
  char     ssid[33] = "";    // second WiFi network to join (the rig's), empty = none
  char     pass[65] = "";
  char     host[40] = "";    // Alpaca server address, empty = find it by discovery
  uint16_t port = 11111;     // used with host
  int16_t  dev = -1;         // telescope device number, -1 = the first one the server lists
};

// What the finder is doing as one word and a colour (the status light; Controls.ino).
struct Look { const char* word; uint8_t r, g, b; bool flash; bool slow = false; };  // slow: a 1 s blink, not 2.5 Hz

// The four ways a guide move can go. RA+ = west, DEC+ = north.
enum class Dir : uint8_t { RA_PLUS, RA_MINUS, DEC_PLUS, DEC_MINUS };

enum class Mode : uint8_t { IDLE, WAITING, FINDING, CALIBRATING, CENTRING, ERROR };
enum class ShSt : uint8_t { OFF, HELLO, VERIFY, CHECK, EXP, SETEXP, START, EXPOSING, SAVING, RESTORE, DONE, FAIL };  // MountAirShoot.ino
// PC mode steps: slews during Find, the calibration test slews, and centring slews.
enum class PcStep : uint8_t { NONE, FIND, CAL_N, CAL_E, CAL_CENTRE, CAL_PULSE, CAL_MOVE_E, CAL_MOVE_W, CAL_MOVE_N, CENTRE };
enum class Phase : uint8_t { MEASURE, WAIT_PULSE, WAIT };

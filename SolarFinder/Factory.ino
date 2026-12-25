// Factory check (8 Dec 2026): one pass/fail test per unit before it ships, over USB serial.
//
//   factory [limit] [minsharp]
//
// Put the finder in its case on the reference rail, aimed at the jig's target (a bright spot on the rail's
// axis), with the finder idle. It reports:
//   ID       the board's MAC address, for the unit's record
//   CAMERA   working, and at least 3 pictures a second
//   AIM      the spot within `limit` arcminutes of the middle of the picture (default 30'): the lens points
//            along the case's mounting axis, so on any reasonable bracket the Sun lands near the middle
//   FOCUS    the sharpness score; pass/fail only when `minsharp` is given (set it from a known good unit)
//   LIGHT    red, green, blue, white, purple, one after the other: checked by eye
// and a final line: FACTORY PASS or FACTORY FAIL. RESET can't be read by the firmware: press it last and
// check the board restarts. Nothing is saved and the mount is never moved. No stored offset: the user's
// first-time setup measures the whole finder-to-main-camera offset anyway (docs/factory-check.md).

static void factoryWait(uint32_t ms) {
  const uint32_t t0 = millis();
  while (millis() - t0 < ms) { camHurry = true; cameraPoll(); delay(5); }  // idle, the camera otherwise takes one every 3 s
}

void factoryTest(float limitArcmin, int minSharp) {
  if (mode != Mode::IDLE) { Serial.println("FACTORY finder busy: stop it first"); return; }
  bool ok = true;
  const uint64_t mac = ESP.getEfuseMac();
  Serial.printf("FACTORY ID %02X:%02X:%02X:%02X:%02X:%02X build \"%s\"\n", (unsigned)(mac & 0xFF), (unsigned)(mac >> 8 & 0xFF),
                (unsigned)(mac >> 16 & 0xFF), (unsigned)(mac >> 24 & 0xFF), (unsigned)(mac >> 32 & 0xFF), (unsigned)(mac >> 40 & 0xFF), FW_BUILD);

  // Camera: working and fast enough
  const uint32_t f0 = frameSeq;
  factoryWait(2000);
  const float fps = (frameSeq - f0) / 2.0f;
  const bool camPass = camOk && fps >= 3.0f;
  ok &= camPass;
  Serial.printf("FACTORY CAMERA %s %.1f pictures/s %dx%d\n", camPass ? "PASS" : "FAIL", fps, frameW, frameH);

  // Aim: the jig's spot near the middle of the picture
  const uint32_t a0 = millis();
  while (!(lastSun.found && !lastSun.partial) && millis() - a0 < 3000) factoryWait(50);
  if (lastSun.found && !lastSun.partial) {
    const float dx = lastSun.x - (frameW - 1) / 2.0f, dy = lastSun.y - (frameH - 1) / 2.0f;
    const float am = sqrtf(dx * dx + dy * dy) * arcsecPerPx() / 60.0f;
    const bool aimPass = am <= limitArcmin;
    ok &= aimPass;
    Serial.printf("FACTORY AIM %s %.1f' off the middle (limit %.0f'): dx %+.1f px dy %+.1f px, %.1f\"/px\n",
                  aimPass ? "PASS" : "FAIL", am, limitArcmin, dx, dy, arcsecPerPx());
  } else {
    ok = false;
    Serial.printf("FACTORY AIM FAIL no whole spot in view (%s)\n", lastSun.partial ? "at the edge" : lastSun.reason);
  }

  // Focus: the sharpness score (higher is sharper)
  if (minSharp > 0) {
    const bool fPass = lastSharpness >= minSharp;
    ok &= fPass;
    Serial.printf("FACTORY FOCUS %s sharpness %d (minimum %d)\n", fPass ? "PASS" : "FAIL", lastSharpness, minSharp);
  } else {
    Serial.printf("FACTORY FOCUS INFO sharpness %d (give a minimum to test it)\n", lastSharpness);
  }

  // Light: every colour, checked by eye
    Serial.println("FACTORY LIGHT watch it: red, green, blue, white, purple");
    const uint8_t C[5][3] = {{255, 0, 0}, {0, 255, 40}, {0, 90, 255}, {255, 255, 255}, {160, 0, 255}};
    for (auto& c : C) { rgbLedWrite(PIN_LIGHT, c[0] * LIGHT_LEVEL / 255, c[1] * LIGHT_LEVEL / 255, c[2] * LIGHT_LEVEL / 255); factoryWait(800); }
    rgbLedWrite(PIN_LIGHT, 0, 0, 0);
    lightRefresh();

  Serial.printf("FACTORY %s\n", ok ? "PASS" : "FAIL");
  Serial.println("FACTORY RESET last: press RESET and check the board restarts");
}

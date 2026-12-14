// St4 bench test, using the Serial Monitor at 115200 baud with "Newline" line ending.
// Pins match the guider (HARDWARE.md §2). Change them for the solar finder.
//
// Commands:
//   ra+ <ms>   ra- <ms>   dec+ <ms>   dec- <ms>    start a pulse
//   stop                                          end all pulses now
//   inhibit                                       toggle inhibit
//   status                                        show state
//
// Test with a multimeter on each ST-4 line before connecting the mount:
// it should drop to < 0.4 V during a pulse and return to the pull-up voltage after.

#include <St4.h>

St4 st4;

void setup() {
  St4::Pins pins;
  pins.raPlus = 25;
  pins.raMinus = 26;
  pins.decPlus = 27;
  pins.decMinus = 33;
  bool ok = st4.begin(pins);   // first thing: outputs LOW

  Serial.begin(115200);
  delay(300);
  Serial.printf("\nSt4 PulseTest. begin() %s. Max pulse %lu ms.\n",
                ok ? "OK" : "FAILED", (unsigned long)st4.maxPulseMs());
  Serial.println("Commands: ra+ <ms> | ra- <ms> | dec+ <ms> | dec- <ms> | stop | inhibit | status");
}

static void printStatus() {
  for (int i = 0; i < 2; i++) {
    St4::Axis ax = (St4::Axis)i;
    Serial.printf("  %s: ", ax == St4::AXIS_RA ? "RA " : "DEC");
    if (st4.isPulsing(ax))
      Serial.printf("%s, %lu ms left\n", St4::dirName(st4.activeDir(ax)), (unsigned long)st4.remainingMs(ax));
    else
      Serial.println("idle");
  }
  Serial.printf("  inhibit: %s\n", st4.inhibited() ? "ON" : "off");
}

void loop() {
  // Report when a pulse finishes, to show the timer ended it while loop() kept running.
  static bool wasPulsing[2] = {false, false};
  for (int i = 0; i < 2; i++) {
    bool now = st4.isPulsing((St4::Axis)i);
    if (wasPulsing[i] && !now) Serial.printf("  %s pulse ended\n", i == 0 ? "RA" : "DEC");
    wasPulsing[i] = now;
  }

  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  line.toLowerCase();
  if (line.isEmpty()) return;

  if (line == "stop")    { st4.stop(); Serial.println("  stopped"); return; }
  if (line == "inhibit") { st4.setInhibit(!st4.inhibited()); printStatus(); return; }
  if (line == "status")  { printStatus(); return; }

  int sp = line.indexOf(' ');
  String cmd = sp > 0 ? line.substring(0, sp) : line;
  long ms = sp > 0 ? line.substring(sp + 1).toInt() : 0;

  St4::Dir dir;
  if      (cmd == "ra+")  dir = St4::RA_PLUS;
  else if (cmd == "ra-")  dir = St4::RA_MINUS;
  else if (cmd == "dec+") dir = St4::DEC_PLUS;
  else if (cmd == "dec-") dir = St4::DEC_MINUS;
  else { Serial.println("  unknown command"); return; }

  if (ms <= 0) { Serial.println("  give a duration in ms, e.g. ra+ 2000"); return; }

  St4::Result r = st4.pulse(dir, (uint32_t)ms);
  Serial.printf("  %s %ld ms: %s\n", St4::dirName(dir), ms, St4::resultName(r));
}

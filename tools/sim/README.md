# Mount simulator

Runs the finder's own firmware on the Mac against a pretend mount and camera, to test the guiding without hardware or the Sun.

```bash
./run.sh                 # every scenario, about 15 minutes
./run.sh pc-flip -v      # one scenario, with the finder's log
./run.sh pc-basic -v     # PC mode: Find, calibrate by slews, hold
./run.sh air-basic -v    # ASIAIR mode
./run.sh web             # commands from the finder's own page, a script and another website (seconds)
```

Needs the Arduino IDE, whose arduino-cli merges the sketch's .ino files the same way as for the board. The firmware is compiled unchanged, apart from Scan.ino (the network scans), which is left out. The pieces of hardware are replaced by stubs in `stubs/`:
- the Arduino clock runs on simulated time, so an hour takes seconds;
- the camera draws the Sun as a soft disc where the mount points it;
- the web server and settings storage do nothing, or keep things in memory;
- WiFi requests go to the pretend Alpaca server or ASIAIR in `sim_main.cpp`.

`SIM_SHIFT_MS=100 ./run.sh NAME` starts the clock a little later: the same scenario with other luck. `main-closeup-off` passes about 6 to 8 times in 10 (its limit is about the finder's own "close enough"), so try a few before blaming a change.
The ST-4 scenarios went with the ST-4 code (25 Dec 2026); results below from before then count them.

## The pretend mount (`sim_main.cpp`, `World`)
- **Guide speed:** RA+, RA− and DEC each set separately.
- **Camera:** turned by any angle, or mirrored (the other side of the pier).
- **Errors:** drift (polar alignment), periodic error, and seeing (frame-to-frame jitter of the Sun's centre).
- **PC, ASIAIR and INDI modes (added 6 Dec 2026):** the mount has RA/Dec coordinates and the real Sun moves across a real sky (6 Dec, 11:30 UTC, near London: the Sun at about 16°). The mount starts at home (pointing at the pole) and is out by a set alignment error (by eye with a compass: 2–9°). The finder reaches it through a pretend **Alpaca server** (`simAlpacaHandle`: discovery, slews, pulse guides, side of pier) or a pretend **ASIAIR** on port 4400 (`simAirHandle`: `scope_goto`, `scope_move` at a slew-rate index, events mixed in among the replies), or a pretend **INDI server** on port 7624 (`simIndiHandle`, `simIndiPoll`: XML, with a camera device as well as the mount). Guide pulses and moves turn the axes, so RA moves cos(Dec) less on the sky.
- **Events:**
  - a GoTo that leaves the Sun off-centre;
  - a knock;
  - a meridian flip, which turns the picture 180°.

## What each scenario checks
- **Calibration:**
  - it succeeds, or fails with the right message;
  - the guide speeds it measures are within about 10% of the true ones;
  - the DEC backlash it measures matches the true backlash, to within what can be measured.
- **Centring and holding:**
  - it centres;
  - the holding error stays under a limit, measured along RA only for RA-only runs;
  - an expected log line appears (a recalibration after a flip, for instance);
  - there is no false "wrong way" recalibration.
- **The finder's own WiFi** (`ap-*`, added 8 Dec 2026), with the finder on the ASIAIR's network:
  - it turns itself off with no phone on it and the mount link open, with the finder idle (`ap-off`) or holding the
    Sun steadily (`ap-holding`; not while slewing, calibrating or first centring);
  - it stays on while a phone is on it (`ap-phone`);
  - after the page's Turn it off now, it comes back once the network has been lost for 30 s (`ap-button-lost`), and not
    for a 10 s blip (`ap-blip`);
  - after Keep it on, it stays on (`ap-keep`).
- **Start by itself after a restart** (added 8 Dec 2026):
  - the finder unplugged mid-session, the Sun still in view: no GoTo, it carries on (`air-replug`);
  - the mount woke "at home" after a power cut 20 min after following the Sun, Sun behind cloud: no GoTo, and the
    page says why (`pc-power-cut`, `air-power-cut`);
  - Find the Sun pressed after that overrides it (`pc-power-cut-override`);
  - a note 40 min old (past the 30 min window): the usual GoTo (`pc-later`); Stop clears the note (`pc-stop-clears`).

## Results, 18 Dec 2026: alt-az mounts, 89 of 89 pass (6 new)
**The pretend alt-az mount** (`W.altaz`): the camera sits on the azimuth and altitude axes, so against RA and Dec the picture turns by the parallactic angle at where the mount points (worked out in `sim_main.cpp` on its own, not with the firmware's `SunPos.h`). The driver answers AlignmentMode 0 and has no side of pier; guide pulses and slews are in RA and Dec (the driver converts them); MoveAxis moves azimuth (axis 0) and altitude (axis 1).
- `pc-altaz`: near London, midsummer, 3 h over noon (the field turns about 45°): holds 0.31′ RMS, no recalibration.
- `pc-altaz-high`: latitude 35°, midsummer, the Sun up to 78° (the field turns over 100° in 3 h): 0.26′ RMS. **With the mount set to Equatorial** (the old behaviour) the same run drifted up to 49′ off and recalibrated ("wrong way"). Near London the old behaviour still held: the centring loop copes with a calibration 45° out.
- `pc-altaz-mirror`: camera mirrored (a diagonal), high Sun: 0.34′ RMS. With the turn deliberately reversed in the firmware, this and `pc-altaz-high` fail (up to 50′), so the scenarios do check the direction.
- `pc-altaz-moveaxis`: guide pulses refused, holds with azimuth and altitude moves, high Sun: 0.39′ RMS.
- `pc-altaz-page`: no AlignmentMode from the driver, Mount type set to Alt-az on the page.
- `indi-altaz`: INDI, Mount type set on the page.

## Moon and planets in the main build (22 Dec 2026): 127 of 127 pass
New: `pc-moon-dim`, `pc-moon-bright` and `air-jupiter-dim` make the pretend camera's brightness follow the exposure
and gain (`W.needExp`), so the finder has to set them, and check the Sun's exposure is put back on Stop.
`pc-moon-altaz` holds the Moon on an alt-az mount. `pc-moon-then-sun` checks the Sun is refused until the filters are
confirmed. The simulator builds with `NIGHT_TEST=0`; the planet scenarios turn planets on themselves.

## The Moon add-on (14 Dec 2026)
Five scenarios with the Moon (17 Dec 2026, 19:00 UTC, 55% lit, 41° up): the pretend camera draws the partly lit Moon
where the mount points, and the finder is started as `/cmd?do=start&body=moon` would. `pc-moon` (Lunar tracking) and
`pc-moon-sidereal` (a mount with no Lunar rate: the corrections keep up with the Moon's own motion) find, calibrate on
the Moon and hold it at 0.3–0.4′ RMS; `air-moon` holds at about 0.5′ RMS with Lunar set; `air-moon-stop` puts the
tracking back to Sidereal on Stop and the finder back on the Sun; `pc-moon-night-off` refuses with night moves off.

## Planets and the film check (15 Dec 2026)
Planet scenarios turn off the planets-wait gate (`planetsReady`), which stays on in the firmware. The pretend
camera draws a night sky: the planet and every catalogue star to mag 4.5 (`StarPos.h`) as blurred points where
they really are. `pc-mars` (Mars 1.35° from Regulus, 13 May 2027 22:00 UTC) and `air-jupiter` find, calibrate,
centre and stop with "… centred: start capturing"; the check is that the planet ends within 1.5 px of the target
and the finder has stopped. `pc-mars-bright-star` knocks the mount, makes the stars three times brighter (Regulus
then outshines Mars) and finds again: it must still end on Mars. `pc-planet-gate` asks for Jupiter with the gate
on and must be refused. Film scenarios turn the film check on: `pc-film-on` (dark daytime sky) runs as usual,
`pc-film-off` (bright sky, level 140) is refused before any move, `pc-moon-film` isn't refused at night and logs
the reminder to put the film back on when stopped.

## Results, 6 Dec 2026: 48 of 48 pass (16 ST-4, 19 PC mode, 8 ASIAIR mode, 5 INDI mode)
**INDI mode** (added later on 6 Dec): a pretend INDI server on port 7624 (`simIndiHandle`), on the same pretend mount, behaving as INDI's own telescope simulator did when checked with `tools/indi_check.cpp`: the mount's properties appear once its driver is connected, the coordinates are pushed every second and go Busy during a slew, and "east" pulses go the opposite way to ASCOM's ("north" too, on pier west). `indi-basic` centres in 4 minutes and holds at 0.17′ RMS, after the pulse check finds both reversals; `indi-flip` recalibrates after a flip; `indi-no-pulses` holds with motion at the slowest slew rate; `indi-no-site` and `indi-no-server` stop with clear messages.

**PC mode** centres in **1–3 minutes** from the home position, against about 20 for ST-4 at 0.5×. Its calibration (two 0.5° slews) takes seconds, and big errors are fixed with one slew. Holding: 0.2–0.7′ RMS.
**ASIAIR mode** centres in 3–4 minutes (8 at a 0.5× slowest rate after a search). Calibration adds two test moves of about 40 s each to measure the move speed. Holding: 0.2–0.6′ RMS.

Found and fixed (6 Dec):
- **From EQMOD's own simulator (EQASCOM 2.00w): "north" pulses moved the mount south** (pier west), its default guide rate is 0.1x, and it offers no solar rate. **Fixes:** the pulse check tests north as well as east and sends the other direction for one that's reversed (checked again after a flip, as the reversal can depend on the side of pier); in PC and ASIAIR modes, centring slews for errors over 3 px that pulses or timed moves would take over 20 s to fix. Scenario `pc-eqmod` (centred in 4 minutes at 0.1x, holding 0.9′ RMS). The slew rule also centres most other scenarios a minute sooner, and holds better in bad seeing (`pc-seeing` 0.82′ → 0.59′ RMS).
- **Other drivers (GSServer, EQMOD, iOptron), from GSServer's source and EQMOD's documented settings** (no mount to hand). **Fixes:**
  - a slew the driver accepts but doesn't carry out (GSServer returns with no error if another program has turned its ASCOM off through its SkyApi; the ZWO driver needed reconnecting before Go Home worked) is now caught: once each slew has settled, the finder checks the mount is within 1° of where it was sent, and stops with "Slew failed: the mount didn't go where it was sent" (scenario `pc-slews-ignored`);
  - a driver that refuses guide pulses (EQMOD set to guide through the ST-4 port) or has CanPulseGuide false now holds with MoveAxis, instead of stopping (`pc-pulses-refused`, `pc-no-pulseguide`);
  - while holding, the finder checks every 20 s that the driver is still tracking, and stops with a message if a meridian or horizon limit stopped it (`pc-limit`);
  - **a bug:** recalibrating after a flip on a driver whose pulses work always ran the MoveAxis test moves, and stopped if the driver had no MoveAxis. Now it skips them once pulses are known to work (`pc-flip-no-moveaxis`).
- **From the first real PC-mode test (an AM3N through ZWO's ASCOM driver): the driver accepted guide pulses but the mount didn't move,** and it said side of pier -1 at home. **Fixes:** a pulse check at the end of calibration switches holding to timed MoveAxis moves when pulses don't move the Sun (judged on a straight-line fit, so bad seeing can't trip it); side of pier is asked again after slews. Scenarios `pc-zwo`, `pc-zwo-pulses`, `pc-moveaxis-replace`, `pc-no-pulse-no-moveaxis`.
- **From the first real ASIAIR test (an AM3N): `scope_is_moving` answers `"none"` even while moving,** so the finder would never have seen a GoTo end. **Fix:** it also watches the pointing change between polls. The pretend ASIAIR now answers the same way, and a new scenario, `air-am3n`, has the AM3N's measured speeds (1x RA, about 8x DEC at the slowest rate).
- **A Sun near the edge of the picture skewed the calibration.** After a search, the disc can be cut off at the frame edge, which moves its measured centre: one run measured the ASIAIR's move speed 40% low, and PC mode's speeds read about 10% low. **Fix:** if any calibration point was near the edge, centre the Sun and calibrate again from the middle.
- **A meridian flip with no side of pier wasn't caught when the correction was a slew.** The wrong-way check only watched guide pulses; each centring slew pushed the Sun further off until it was lost. **Fix:** after a centring slew, if the error grew, calibrate again (also covers Alpaca drivers with no SideOfPier).
- **ASIAIR test moves of a fixed 4 s moved the Sun under half a pixel,** so the speed read ±20%. **Fix:** each test move runs until the Sun has moved 4 px (at most 60 s), and the speed is a straight-line fit of position against time over every frame of the move, so start and stop delays drop out. Now within about 1% (5–10% with strong drift).
- **After a meridian flip, PC mode's first centring slew went the wrong way** before the 10-second side-of-pier check ran. The new after-slew check caught it, but **fix:** the side of pier is now read just before every centring slew.
- Also checked: the finder refuses at night, with the site at 0, 0, while the ASIAIR is guiding, and when every GoTo is refused; a mount 30° out ends the search with a clear message after about 4 minutes.

## Results, 2 Dec 2026: 16 of 16 pass
Found and fixed in the firmware:
- **No recalibration after a meridian flip.**
  - **Before:** the old calibration pushed the Sun the wrong way a little each step, too slowly for the jump check, so the finder chased it off the frame.
  - **Fix:** a wrong-way check now compares where the corrections should have moved the Sun with where it went.
- **Bad seeing made the guide speed read about 30% slow.**
  - **Cause:** calibration fitted the length of each move. With jitter, a length reads high near the start of a leg.
  - **Fix:** it now fits x and y against pulse time, with a knee for dead time (backlash). A knee is accepted only when it beats the noise clearly.
- **Bad seeing set off the wrong-way check.**
  - **Fix:** calibration now measures the jitter ("Sun's centre jitters … px"). The check waits until the push is 3.5 times the noise it carries.
  - In bad seeing a flip is caught more slowly, but it is still caught (scenario `seeing-flip`).

Worth knowing:
- **Centring from 40 px off takes about 20 minutes at 0.5× guide speed, about 6 of them calibrating.**
  - This is the guide speed's limit. At 1× it's about 15 minutes.
  - A GoTo that lands closer, or the larger frame on the S3 (the same move in more, finer pixels), doesn't change the time in minutes. It's set by how far the mount must move at guide speed.
- **5 s of DEC backlash is only about 0.25 px at 320×240 with the 16 mm lens.**
  - That's below what can be measured, so it reads as none.
  - That doesn't affect holding.
  - 20 s of backlash is measured to within about 2 s.
- **Strong drift skews the measured guide speeds by up to about 15%.** Holding still passes.

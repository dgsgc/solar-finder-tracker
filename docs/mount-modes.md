# Solar finder: the ways to use it

Plan agreed on 1 Dec 2026; **wireless made the main route on 6 Dec 2026** (owner: "lets build that as the primary route, leave ST4 in as a backup for now but i think we may eventually remove it").

| Rig | How the finder moves the mount | Getting the Sun into view | What the user does | Status |
|---|---|---|---|---|
| **Windows PC at the scope** (NINA, SharpCap, FireCapture), mount's USB in the PC | **PC mode (main):** ASCOM Alpaca over WiFi, through the PC's mount driver | The finder works out where the Sun is, slews there and searches | Level the mount, point it roughly north, press Find. Setup: [pc-setup.md](pc-setup.md) | Firmware written; passes 19 situations in the Mac simulator; checked against ASCOM's telescope simulator and a real ZWO AM3N through ZWO's driver (ZWO's driver ignores guide pulses, so it holds with MoveAxis). **Not tested yet:** the finder itself moving a real mount this way |
| **ASIAIR** | **ASIAIR mode (main):** the ASIAIR's mount commands on port 4400, over WiFi; nothing to install | As PC mode | As PC mode | Firmware written; passes 8 situations in the Mac simulator; works with a ZWO AM3N through an ASIAIR, on the real Sun (22 Dec 2026). **Not tested yet:** a meridian flip, other mounts. asiair-mode-plan.md |
| **StellaVita, StellarMate, Astroberry, KStars/Ekos** (INDI rigs) | **INDI mode:** the rig's INDI server, port 7624, over WiFi; nothing to install | As PC mode | As PC mode; type the rig's address. [indi-mode.md](indi-mode.md) | Firmware written (6 Dec 2026); checked against INDI's telescope simulator; passes 5 situations in the Mac simulator. **Not tested yet** on a real mount. StellaVita: one owner reports KStars connecting to it on port 7624, so it should work |
| **Handset rigs, visual, trackers** (and any ASIAIR if ZWO ever closes port 4400) | **ST-4 mode (backup):** relays on the ST-4 port, an add-on | The ASIAIR's or handset's GoTo Sun, stopped when the finder says so | Press the button, start the GoTo, stop it when told | Firmware written; passes 16 situations in the simulator. **Not tested yet** on a real mount |

ST-4 stays for now as the fallback: for mounts with no PC or ASIAIR link, and in case ZWO ever closes port 4400. It may be removed later. Without it, the main build is just the S3 board, camera, lens and filter: no relays, no guide lead.

The capture always stays where it is now: SharpCap on the PC, the ASIAIR, or the camera itself. The finder only points and holds.

## ST-4 mode: watch, then take over

The ASIAIR (and some handsets) never finish a GoTo to the sun: they slew, try to plate solve, fail and try again. So the finder doesn't wait for the GoTo to end; it watches what the camera sees.

1. Press the button (or **Start**) before or during the GoTo. With no sun in view the finder shows **WAITING: GoTo the Sun now**. It sends no pulses.
2. When the disc appears it shows **SUN FOUND: stop the GoTo** (the screen flashes).
3. Once the sun has stayed within 1.5 px for 3 s, the mount has stopped: it shows **Taking over**, calibrates if it isn't calibrated yet, then centres and holds over ST-4.
4. If the sun jumps while it's calibrating or holding (much further than its own pulses could move it: the GoTo retried, or someone slewed), it stops pulsing and goes back to step 2. A spoiled calibration starts again; centring just carries on.
5. It gives up after 10 minutes with no sun.

Things for the user to remember: ASIAIR guiding is off for solar anyway; set the mount to the solar tracking rate.

## PC mode: fully automatic (ASCOM Alpaca)

**Why Alpaca:** the mount's USB is plugged into the PC, and the PC's ASCOM driver already speaks that mount's own language. **ASCOM Remote** (free, from ascom-standards.org) shares the driver on the network as Alpaca: plain HTTP with JSON replies. So one piece of finder code works with every mount that has an ASCOM driver. Some drivers serve Alpaca themselves, without ASCOM Remote (check the driver's settings).

**Network:** the finder keeps its own WiFi network for the phone, and can also join a second network (the rig's: home WiFi or the PC's hotspot) set on its web page. It finds the Alpaca server by Alpaca's own discovery broadcast on both networks, or you can type the PC's address. A PC joined to the finder's own network works as well.

**First-time setup in PC mode:** press **Find the Sun** (it finds the sun and calibrates), centre the sun in the main camera with the page's **Nudge** buttons (small slews of 1–60′), then **Set target here**.

**Pressing the button (or Find):**
1. Connect to the mount through Alpaca and read its site latitude and longitude, its UTC time and whether it wants J2000 or of-date coordinates. If the PC's time can't be read, the time sent by the phone's web page is used.
2. Work out the sun's RA, Dec and altitude (low-precision solar formula, about 0.01°, far better than needed). Refuse if the sun is below 5°.
3. Unpark if parked, set tracking on at the solar rate (sidereal if the driver has no solar rate), and slew to the sun.
4. When the slew ends, look. If the sun isn't in view, search: a square spiral of slews, 6.5° apart (the field is 13° × 10°), up to 3 rings (±19.5°, 48 positions, a few minutes). An unaligned mount that is level and pointed north with a phone compass should be within a few degrees.
5. **Calibrate by slewing** (seconds, instead of minutes of guide pulses): note the sun's position, slew 0.5° north, look, slew 0.5° east, look. That gives exactly how the finder's picture moves for north and east on the sky, whatever way round the finder is mounted. If a test slew loses the sun off the edge, it tries the other way. If the Sun was near the edge of the picture (the disc cut off, so its centre reads wrong), it centres the Sun and calibrates again (added 6 Dec 2026, after the simulator showed skewed speeds).
6. **Centre:** big errors (over 8 px, about 20′) are fixed with one small slew; smaller ones with Alpaca pulse guides at the driver's guide rate. Then hold, as in ST-4 mode.
7. **Meridian flips:** it reads the side of pier every 10 s, and after a flip it calibrates again by slewing (a few seconds). Drivers with no side of pier (and ASIAIR mode) rely on the wrong-way checks instead, including one after each centring slew: if the error grew, it calibrates again.

8. **Alt-az mounts (added 18 Dec 2026; not tested yet on a real mount):** on an alt-az mount the camera turns with the azimuth and altitude axes, so against RA and Dec the picture slowly turns through the day by the change in the Sun's parallactic angle (field rotation). The finder asks the driver's AlignmentMode (0 = alt-az), or takes the page's **Mount type** (Network and PC address: Ask the driver, Alt-az, Equatorial; needed for INDI, which doesn't say). On alt-az it notes the parallactic angle when it calibrates and, while holding, turns the calibration by the change every 5 s (logged every 5°), so it never needs recalibrating for it. If guide pulses don't work and it holds with MoveAxis, those moves are azimuth and altitude, which don't turn against the camera: their test moves measure each axis's direction in the picture instead. Equatorial LX200-protocol mounts work through any ASCOM or INDI LX200 driver as before. Not through the ASIAIR yet.
   - **Why it matters:** in the simulator near London (latitude 51.5°) the field turned about 45° over 3 hours around midsummer noon, and the old firmware still held (the centring loop copes with a calibration that far out). At latitude 35° in midsummer, with the Sun at 78°, the field turned over 100° in 3 hours: the old firmware drifted up to 49′ off and recalibrated; with the turning it held at 0.26′ RMS.

**Safety:** the slews and the search sweep the main scope round the sun, so the main scope's solar filter must be on before pressing Find, as for any GoTo to the sun. Stop (button or page) aborts a slew.

**Things the PC side needs (one-off setup):**
- ASCOM Remote, with the mount's driver added and its Alpaca port (default 11111) allowed through the Windows firewall.
- The mount's site latitude, longitude and the PC's clock set correctly (NINA users have these already).
- If SharpCap or NINA also connect to the mount at the same time, the driver must allow two connections (a local-server driver does; otherwise connect them through ASCOM Remote too, or through ASCOM Device Hub). For solar imaging SharpCap doesn't need the mount at all.

**ASIAIR mode (built 6 Dec 2026):** fully automatic Find for ASIAIR users with no PC and no ST-4 cable, through the ASIAIR's unauthenticated mount commands on port 4400. Works with a ZWO AM3N through an ASIAIR.

**INDI mode (built 6 Dec 2026):** StellarMate, Astroberry, KStars/Ekos rigs and possibly StellaVita, through the INDI server on port 7624. It answers PC mode's requests from INDI, so the flow is PC mode's. Works with INDI's own telescope simulator and in the Mac simulator. Not tested yet on a real mount. See [indi-mode.md](indi-mode.md).

**Not planned:** plugging the mount's USB straight into the finder (needs an ESP32-S3 as USB host, a USB-serial driver and a protocol per brand), syncing the mount on the sun (it would disturb a night-time pointing model).

**Later:** a SharpCap Pro script that watches the finder's `/status` and records whenever it's holding.

## Where it is in the firmware

| File | What |
|---|---|
| `SolarFinder/SolarFinder.ino` | The modes (`WAITING`, `FINDING`, `CALIBRATING`, `CENTRING`), the jump check, and guide pulses sent through `drivePulse()` to ST-4 or Alpaca |
| `SolarFinder/Panel.ino`, `Page.h` | The case screen's WAITING / SUN FOUND / FINDING views; the page's **Mount** card (mode, second network, PC address, Test connection, Nudge) |
| `SolarFinder/Mount.ino` | PC mode: second WiFi network, Alpaca discovery and requests, Find, the search spiral and slew calibration (shared with ASIAIR mode) |
| `SolarFinder/MountAir.ino` | ASIAIR mode: the port 4400 link, timed moves in place of guide pulses, the move-speed test moves |
| `SolarFinder/MountIndi.ino`, `IndiParse.h` | INDI mode: the port 7624 link, reading the server's XML, and PC mode's Alpaca requests answered from INDI properties |
| `SolarFinder/SunPos.h` | The sun's position and altitude, and reading the mount's UTC time |
| `SolarFinder/AlpacaParse.h` | Reading values out of Alpaca's JSON replies |
| `tools/test_offboard.cpp` | Tests for those two on the Mac: `c++ -std=c++17 -I ../SolarFinder test_offboard.cpp -o /tmp/t && /tmp/t` |
| `tools/alpaca_sim.py` | A pretend Alpaca mount for the Mac, to bench-test PC mode without a mount or PC |
| `tools/asiair_sim.py` | A pretend ASIAIR (port 4400) for the Mac, to bench-test ASIAIR mode |
| `tools/asiair_4400_test.py` | The day-time tests of a real ASIAIR's mount commands, from the Mac |
| `tools/indi_check.cpp` | INDI mode's own code run on the Mac against a real INDI server (INDI's simulator, or a rig) |
| `tools/sim/` | The Mac simulator: the real firmware against a pretend mount; `pc-*` and `air-*` scenarios for these modes |

## Test steps
0. **Mac simulator** (done 6 Dec 2026): PC mode runs in full against a pretend Alpaca mount in `tools/sim` (`./run.sh pc-basic -v`): Find from the home position, the search, calibration by slews, centring, holding, a meridian flip, a knock, bad seeing, a wrong guide rate, and the refusals (night, site 0, 0, mount 30° out).
1. **Bench, ST-4 mode, lamp:** Start with the lamp out of view (WAITING), bring it in by moving the board (SUN FOUND), hold still (Taking over). Move it sharply while it calibrates or centres: it should say *Sun moving* and recover.
2. **Bench, PC mode, Mac:** run `tools/alpaca_sim.py` on the Mac while it's on the finder's network. Check discovery, connect, the reported sun position, and that Find sends a slew and then the search slews (the lamp won't move, so it will search and give up).
3. **Windows PC:** ASCOM's telescope simulator plus ASCOM Remote, the same as 2 but through a real ASCOM stack.
4. **AM3N by day,** mount connected to the mini PC: Find, calibrate, centre, hold; then force a pier-side change.
5. **AM3N with the ASIAIR:** ST-4 mode with the ASIAIR's GoTo Sun.

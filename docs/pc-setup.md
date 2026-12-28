# PC setup: the finder drives the mount through your Windows PC

The main way to use SFT (decided 6 Dec 2026). The mount's USB cable goes to the Windows PC at the scope, the PC you already run NINA, SharpCap or FireCapture on. The finder reaches the mount over Wi-Fi through the PC's mount driver, using **ASCOM Alpaca**. You press **Find the Sun**: it slews there, searches if needed, calibrates, centres and holds.

No handset is needed, and no software from us goes on the PC: everything below is free, standard ASCOM.

**Status:**
- PC mode has run in full against a pretend mount on the Mac: 19 situations in the simulator, see `tools/sim/README.md`.
- **6 Dec 2026: checked against ASCOM's own telescope simulator** (ASCOM Alpaca Simulators / OmniSim, on the test mini PC, port 32323) with `tools/alpaca_check.py`, which sends the firmware's exact requests. The firmware's parsers (`tools/alpaca_parse_check.cpp`) read every reply:
  - discovery, the device list, connect, the site, the time (`utcdate` with 7 decimal places), coordinates of date, the solar rate, the side of pier and the guide rates;
  - slews were accepted at once, `slewing` ended when they did, and each landed within 0.02′ of the target;
  - pulse guides of 2 s reply straight away (the driver guides in the background for about 2.15 s) and moved the right way by the right amount;
  - `abortslew` stopped a slew.
- **6 Dec 2026, evening: a real mount.** A bare ZWO AM3N on a desk, USB to the mini PC, ZWO's ASCOM driver (ASI Mount 6.5.27, in the 6.5.37 package) shared by ASCOM Remote 6.7.1. `alpaca_check.py --move --real-mount --pretend-ha -1.5` (a pretend Sun 13° up, since it was night):
  - every reply read by the firmware's parsers; site, UTC, coordinates of date, solar rate, guide rate 0.5x;
  - **side of pier is -1 (unknown) at home** and 1 after the first slew. The firmware now asks again after slews (scenario `pc-zwo`);
  - slews: 112° from home in 21 s, 0.5° in about 1 s, landing within 0.2′. **`slewing` goes false about 0.3 s before the mount stops** (the position catches up 0.2–0.4 s later); the finder's 1.5 s settle after a slew covers it;
  - `abortslew` stops a fast slew in about 1.2 s (it slows down first);
  - **pulse guides are accepted (no error) but do nothing.** Checked the same evening by calling the driver directly through COM on the PC (no ASCOM Remote) and reading ZWO's own log (`%LOCALAPPDATA%\ZWO\ASIMount\Logs\ASIMount_<date>.log`):
    - every `PulseGuide` call (north, south, east and west; 5 s and 10 s) is logged as `PulseGuide Set` and then, in the same millisecond, `PulseGuide: Over`. No command goes to the mount, and `ispulseguiding` is never true;
    - the same with tracking at sidereal rate instead of solar, and with tracking off;
    - `moveaxis` at the guide rate (0.5x) for 5 s does go to the mount (`SetMoveRate: 0.5` in the log) and shows in the position: 30″ in RA and 37″ in Dec against 37.6″ expected. So the position report does include small moves; the pulses really are dropped by ZWO's driver (6.5.27), not by ASCOM Remote.
  - `moveaxis` moved both axes and stopped on `Rate=0`, at speeds that don't match the asked rate (2x asked: about 1.1x in DEC); tracking stays on. At 0.5x it was right in both axes (RA 0.4x, Dec 0.49x by the position). The finder measures the speeds anyway.
- **The finder now checks** (6 Dec 2026): in PC mode, calibration ends with a **pulse check**, chained 2 s guide pulses east and then north (each up to 45 s, or until the Sun has moved 1.5 px), which also finds a direction the driver reverses. If they moved it less than 30% of what the guide rate says, it **holds with MoveAxis instead**: timed moves at 2x sidereal, at most 2 s each, stopped by the finder, with east, west and north speeds and directions measured by test moves (about 1.5 minutes). The choice is kept for the next Find. If the driver can't MoveAxis either, it stops and says so. Simulator scenarios `pc-zwo-pulses`, `pc-moveaxis-replace` (a driver whose RA MoveAxis replaces tracking, so east and west differ) and `pc-no-pulse-no-moveaxis`.
  - As with ASIAIR mode, a MoveAxis move keeps going until it's stopped: the finder only uses short ones, and Stop sends `Rate=0` on both axes as well as `abortslew`.
- **6 Dec 2026, later: GSServer, EQMOD and Sky-Watcher's SynScan App driver** (each with its own simulator or demo mount) passed `alpaca_check.py --move`: see "Driver notes". **Not tested yet** on a real Sky-Watcher or iOptron mount, or with the finder itself moving one. What's known about them so far (6 Dec 2026, from GSServer's source and EQMOD's settings), and what the finder now does about it, is under "Driver notes" below; each case has a simulator scenario.
- Next tests: a real mount's driver through ASCOM Remote by day, then the finder itself once the S3 board runs.
- To try it on a PC: start **ASCOM Alpaca Simulators** (ASCOM Platform 7), allow it through the firewall, then on the Mac `python3 tools/alpaca_check.py` (read only), or `--move` (moves only a device that calls itself a simulator).

## What the PC needs (once)

### 1. ASCOM Platform
The standard Windows layer for astronomy devices, from https://ascom-standards.org. NINA users usually have it already.

### 2. The mount's ASCOM driver
| Mount | Driver |
|---|---|
| Sky-Watcher (EQ6-R, HEQ5, EQM-35, AZ-EQ6…) | **GSServer** (free) or EQMOD |
| Sky-Watcher on Wi-Fi or with SynScan USB | **SynScan App** (Windows) with Sky-Watcher's "SynScan App Driver" |
| ZWO AM3 / AM5 / AM7 | ZWO's ASCOM mount driver, from ZWO's download page |
| iOptron (CEM, GEM) | iOptron Commander / iOptron ASCOM driver |
| Celestron | Celestron's ASCOM driver (CPWI, or the Unified driver through the handset) |
| Others | the maker's site, or the driver list at ascom-standards.org |

Plug the mount's USB straight into the PC. Mounts with a USB socket on the mount itself don't need the handset at all.

### 3. ASCOM Remote
**ASCOM Remote**, free from ascom-standards.org, shares the driver on the network, which is what the finder talks to. A driver that serves Alpaca itself (check its settings) doesn't need it.
1. In ASCOM Remote's **Setup**:
   - add the mount (a Telescope device) and choose its driver;
   - set the server to listen on the network, not only on the PC itself (localhost);
   - keep the port at **11111**, and leave **discovery** on.
2. Let it through the **Windows firewall** when asked, on private networks, or add a rule for port 11111 (TCP) and 32227 (UDP, discovery).
3. Start the server. Start it before each session, or set it to start with Windows.

### 4. The site and the time
- **The mount's site** (latitude and longitude) must be set in the driver. With no handset there's no GPS, and the finder works out where the Sun is from this. If it's never been set, the finder says "The mount's site is 0, 0" and won't move.
- **The PC's clock** must be right to within a few minutes. Windows' internet time is fine.

### 5. If NINA, SharpCap or FireCapture also use the mount
- The driver has to accept more than one program at once. Most do: GSServer, EQMOD, and ASCOM "local server" drivers.
- If yours doesn't, connect the other program through ASCOM Remote too (as an Alpaca device), or through ASCOM Device Hub.
- For plain solar video the capture program doesn't need the mount at all.

## The network
The finder and the PC must be able to reach each other. Any of these works:
- **At home:** the PC on the home Wi-Fi or wired. On the finder's page, **Mount ▸ Network and PC address**, set **Second Wi-Fi network** to the home Wi-Fi.
- **In the field:** turn on the PC's mobile hotspot (Windows Settings ▸ Network ▸ Mobile hotspot), and set the finder's second network to it.
- **Or:** join the PC to the finder's own Wi-Fi (`SolarFinder`). The PC then has no internet while it's joined.

Leave **PC address** blank and the finder finds the PC by Alpaca discovery. If discovery is blocked, type the PC's IP address.

## At the scope, each time
1. **Main scope's solar filter on**, or the scope capped. The finder's slews and search sweep it round the Sun.
2. **Level the mount, and point the polar axis roughly north.** A phone compass is fine. The search covers about ±20°, so a few degrees out doesn't matter.
3. **Start in the home position:** counterweight down, scope pointing at the pole. Without a handset, the driver assumes the mount starts there (check your driver's manual).
4. Power on, plug in the mount's USB, and start ASCOM Remote.
5. On the finder's page: **Mount ▸ Moves the mount with: PC (ASCOM Alpaca)**, then **Test**. The log shows the mount, the site, and where the Sun is.
6. Press **Find the Sun** (on the page, or the button on the case).

**What happens next:**
- **Slewing to the Sun,** then **Searching n/48** if it isn't in view. The search takes up to about 4 minutes.
- **Calibrating:** two 0.5° test slews, a few seconds.
- **Centring,** about 1–3 minutes, then holding.
- **After a meridian flip** it notices the side of pier change and recalibrates by itself.

**The first time only:** after Find, centre the Sun in your main camera with the page's **Nudge** buttons, then press **Set target here**. From then on Find centres it there.

## Driver notes
| Driver | What matters for the finder |
|---|---|
| **ZWO ASI Mount** (AM3, AM5, AM7) | Works with an AM3N. **Ignores guide pulses** (logs `PulseGuide: Over` and sends nothing), so the finder holds with MoveAxis. Side of pier is unknown (-1) until the first slew. Once, Go Home did nothing until the driver was disconnected and reconnected. |
| **GSServer** (Sky-Watcher) | **Not tested yet on a real mount.** Works in GSServer's simulator (1.2.2.7 with its built-in simulator mount, through ASCOM Remote): every reply read; solar rate offered; slews land within 0.07′ and `slewing` ends when the mount stops; 2 s pulses move the right way by about the guide rate (Dec 15.1″ of 15.0″, RA 12.5″ of 13.9″), replying at once and guiding in the background; `abortslew` stops a slew. Side of pier 0 at home, 1 after a slew. The default site is 56.76° N, 5.85° W: set your own. From its source: if another program turns its ASCOM off (through GSServer's SkyApi), it accepts slews with no error and doesn't move, which the finder now catches. Needs ASCOM Remote (it doesn't serve Alpaca itself). |
| **EQMOD** (EQASCOM, Sky-Watcher) | **Not tested yet on a real mount.** Works in EQMOD's simulator (EQASCOM 2.00w, its "EQMOD ASCOM Simulator" driver, through ASCOM Remote): every reply read; slews land within 0.01′; `abortslew` works. Three things the finder now handles: **no solar rate** over ASCOM (TrackingRate 2 is refused; the finder tracks at sidereal and holding makes up the difference); a **default guide rate of 0.1x** (centring then slews for anything that pulses would take over 20 s to fix; 0.5x or more is still better, as PHD2 advises); and **"north" pulses that moved the mount south** (pier west), so calibration's pulse check now tests north as well as east and sends the other direction if one is reversed, checking again after a meridian flip. EquatorialSystem reads 0 ("other"), treated as of-date. Default site 14.58° N, 120.95° E: set your own. Turn on **ASCOM pulse guiding** in its setup (as for PHD2): set to the ST-4 port it won't take ASCOM pulses, and the finder then holds with MoveAxis. Its RA limits can stop tracking at the meridian: the finder notices and stops. Use the "EQMOD ASCOM HEQ5/6" driver for a real mount. |
| **SynScan App Driver** (Sky-Watcher's SynScan App, Windows) | **Not tested yet on a real mount.** Works in the app's demo mode (SynScan Pro 2.6.11 with its built-in emulator mount, driver 1.5.1, through ASCOM Remote): every reply read; solar rate offered; slews land within 0.06′; 2 s pulses move the right way by the guide rate (0.5x: Dec 15.1″ of 15.0″, RA 14.0″ of 13.9″); `abortslew` works; side of pier 1 after a slew; coordinates of date (EquatorialSystem 1). The driver talks to the SynScan App, which must be running and connected to the mount. Two things to know: **the driver reads the site from the app only when it connects**, so if the app's location wasn't set (or its location sensor hadn't answered) at that moment it reports 0, 0 and the finder won't move: set the location in the app, then Disconnect and Connect in ASCOM Remote. And **if it finds the SynScan App at more than one address it asks on the PC which one** (a "Hosts" window, sometimes behind other windows), and connecting waits until someone picks one: choose 127.0.0.1 when the app runs on the same PC. With the app on the same PC no firewall rule is needed for it. |
| **Celestron** (CPWI / Unified driver) | Not tested yet: neither has a simulator or demo mode we could find, so it needs a real Celestron mount. PHD2 users report pulse guiding through these drivers works on some mounts and fails on others; the finder's pulse check falls back to MoveAxis if pulses don't move the Sun. |
| **iOptron** (Commander / ASCOM driver) | Not tested yet: no source or simulator. The mounts have a solar rate (`:RT2#`). Its meridian treatment can stop tracking at the meridian, which the finder now notices. |

## When it doesn't work
| The finder says | Check |
|---|---|
| No Alpaca server found | ASCOM Remote is running and listening on the network, not just localhost; the firewall allows ports 11111 and 32227; the finder is on the same network as the PC. Or type the PC's address. |
| The Alpaca server has no telescope (mount) device | Add the mount in ASCOM Remote's Setup |
| The mount's site is 0, 0 | Set the latitude and longitude in the mount driver. SynScan App: set it in the app, then Disconnect and Connect in ASCOM Remote |
| The sun is too low | It's below 5°, or the site or the PC's clock is wrong |
| Sun not found within 20 deg | The mount isn't level, isn't pointing north, or didn't start in the home position; or the site or time is wrong |
| Slew failed: the mount didn't go where it was sent | The driver accepted the slew but didn't move: a driver that needs disconnecting and reconnecting (ZWO's once needed that), or GSServer with ASCOM turned off by another program |
| Holding lost: the mount stopped tracking | The driver stopped tracking, usually at a meridian or horizon limit. Check the mount is clear, then press Find again (after a flip if needed) |
| Calibration failed: the sun hardly moved | The finder isn't fixed to the scope, or the mount isn't moving (the driver is in simulator mode, or parked) |

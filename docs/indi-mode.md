# INDI mode

**Status, 6 Dec 2026: built.** The owner asked for it the same day. It has been tested against INDI's own telescope simulator (`indi_simulator_telescope` from libindi, in a Linux container on the Mac) with `tools/indi_check.cpp`, which runs the firmware's own INDI code, and in the Mac simulator (5 scenarios). It hasn't been run on a real StellarMate, Astroberry or StellaVita, or on the board.

For Linux rigs that drive the mount through **INDI** rather than ASCOM: **StellarMate**, **Astroberry**, a Pi or mini PC running **KStars/Ekos**, and possibly **ToupTek's StellaVita**. The owner, 6 Dec 2026: StellarMate, Astroberry and StellaVita "could be worth doing as well".

## Using it
1. Start the rig's equipment profile in Ekos (or StellarMate's app, or the INDI web manager), so the INDI server is running with the mount's driver. Ekos sets the mount's site and time when it connects; the finder needs the site.
2. On the finder's page, under **Mount**, choose **INDI (StellarMate, Astroberry, Ekos)**.
3. Under **Network and rig address**: join the rig's WiFi (StellarMate's hotspot, or home WiFi) as the second network, and type the rig's address or name (`stellarmate.local`, `astroberry.local`, or its IP address; `host:port` if the server isn't on 7624).
4. **Test**, then **Find the Sun** as in PC mode, with the main scope's solar filter on.

Ekos can stay connected (INDI allows several clients). Don't run Ekos guiding at the same time: the two would fight.

## How it works
It works the same way as PC mode (slew to the Sun, search, calibrate by slewing, centre, hold). Only the link to the mount changes.

**The link:** the INDI server (`indiserver`) listens on **TCP port 7624**, and every INDI client talks to it in plain XML. The finder is one more client next to Ekos. `SolarFinder/IndiParse.h` reads the server's stream one character at a time and keeps only the mount's properties that matter. `SolarFinder/MountIndi.ino` answers PC mode's own Alpaca requests from them (`alpacaCall()` hands each one over), so all PC mode's checks work unchanged: the landing check after each slew, the pulse check (MoveAxis if pulses don't move the Sun, and reversed directions), side of pier and meridian flips, and the tracking check.

What the finder uses, all standard INDI telescope properties:

| Finder needs | INDI property |
|---|---|
| Device list, then updates | send `<getProperties version="1.7"/>`; the server answers with `def…Vector` for each property, then `set…Vector` as values change |
| Site | `GEOGRAPHIC_COORD` (LAT, LONG 0–360° east, ELEV) |
| Time | the timestamp on the server's latest message (the rig's own clock), else the phone's time. `TIME_UTC` only holds the time Ekos last set, so it isn't used |
| Slew to the Sun | `ON_COORD_SET` = TRACK, then `EQUATORIAL_EOD_COORD` (RA hours, DEC degrees, of date). The slew is done when the property's state goes from Busy back to Ok |
| Solar rate, tracking on | `TELESCOPE_TRACK_MODE` = TRACK_SOLAR (if offered), `TELESCOPE_TRACK_STATE` = TRACK_ON |
| Guide pulses | `TELESCOPE_TIMED_GUIDE_NS` / `_WE` (ms), if the driver has them; guide rate from `GUIDE_RATE` where offered |
| MoveAxis (fallback) | `TELESCOPE_MOTION_NS` / `_WE` at the slowest `TELESCOPE_SLEW_RATE` (calibration measures the speed; the user's rate is put back on the next GoTo or Stop) |
| Stop | `TELESCOPE_ABORT_MOTION` |
| Side of pier | `TELESCOPE_PIER_SIDE` (not every driver) |
| Unpark | `TELESCOPE_PARK` = UNPARK |

All the checks added for Alpaca drivers carry over: whether each slew landed, whether pulses move the Sun (MoveAxis if not), north/east reversal, tracking stopped at a limit, side of pier.

**Finding the server:** INDI has no discovery broadcast, so the rig's address or name is typed on the page. The INDI server only runs while an Ekos profile is started, so "No INDI server at …: is the rig's Ekos (or INDI) profile started?" has its own message.

**The device:** a rig has several INDI devices (camera, focuser…). The finder picks the first whose `DRIVER_INFO` says it's a telescope, else the first with equatorial coordinates. If the mount's driver isn't connected yet, the finder connects it (`CONNECTION`).

## Test results, 6 Dec 2026
Against **INDI's telescope simulator** (libindi from Ubuntu 24.04), `tools/indi_check.cpp --move`:
- every answer read: site, time from the message timestamps, coordinates of date, solar rate offered, pulse guiding, motion, side of pier, guide rate 0.5x;
- slews land within 0.03′, and the coordinates go Busy, then Ok, when they end; abort stops a slew;
- 2 s pulses move by the guide rate, replying at once;
- **INDI's "east" pulse moves the opposite way to ASCOM's "east"** (on both sides of the pier), and in the simulator "north" goes south on pier west. The finder's pulse check finds both and sends the other direction (scenario `indi-basic`);
- motion at the slowest rate ("1x") moves about 14″/s, and the user's slew rate comes back afterwards.

In the **Mac simulator** (a pretend INDI server on the same pretend mount, behaving like INDI's simulator): `indi-basic` (centred in 4 minutes, holding 0.17′ RMS), `indi-flip`, `indi-no-pulses` (holds with motion), `indi-no-site`, `indi-no-server`.

To run the check: `docker run -d --name indisim -p 7624:7624 ubuntu:24.04 sleep infinity`, `docker exec indisim bash -c 'apt-get update && apt-get install -y indi-bin'`, `docker exec -d indisim indiserver indi_simulator_telescope`, then build and run `tools/indi_check.cpp` (its first lines say how; `--site lat,lon` sets the simulator's site, which starts at 0, 0, as Ekos would).

## StellaVita
The newest of these controllers, and the one gaining users (owner, 6 Dec 2026), so the most worth confirming. A user report (AstroBin) says StellaVita is INDI-based, on Linux. ToupTek don't document its mount protocol or remote access, but **one owner on Cloudy Nights (StellaVita 2.0 software) connected KStars/Ekos to it on INDI's standard port 7624**, which is the connection the finder makes ([thread](https://www.cloudynights.com/forums/topic/992230-touptek-stellavita-with-version-20-software/)). So INDI mode should work as it is: type the StellaVita's address, nothing else to set. Not confirmed on a unit yet. **To check on a real one:** `tools/indi_probe.py` reports what the rig sends (read only); then `tools/indi_check.cpp --host <its address>` (read only, then `--move`, with someone watching). Don't let the StellaVita guide at the same time.

## Still to test
- A real StellarMate or Astroberry with a real mount, by day: `indi_check.cpp --move --real-mount` first, then the finder itself on the S3.
- A StellaVita (the most useful real test): `indi_probe.py` (an owner has been asked), then `indi_check` read only, then `--move --real-mount` by day.
- StellarMate, Astroberry (now Astroberry OS, free), AstroArch and KStars/Ekos rigs: the same INDI server as the simulator, so expected to work; untested, and not planned unless someone with one can try it.
- Mount drivers whose properties differ from the simulator's (some name their slew rates differently, some have no `TELESCOPE_PIER_SIDE` or `GUIDE_RATE`; the finder copes with each missing one, as for Alpaca drivers).

# Signal K display: as-built specification

| | |
| --- | --- |
| Status | Describes what exists: commit `9543edd` (2026-12-30) plus the satellite count on POS the [info tab](2026-12-30-info-tab-design.md) and [hold to dim](2026-12-30-hold-to-dim-design.md) |
| Hardware | Waveshare ESP32-S3-LCD-1.47B |
| Basis | Source code, README and a successful build. Behaviour was not re-tested on the board for this document. |

The README explains how to set up and use the device. This document defines how it behaves, so that
later changes have something to be checked against. Requirement numbers (`DAT-2`) are stable: add
new ones, don't renumber.

## 1. Purpose

A small WiFi instrument for a boat. It reads navigation data from a Signal K server and shows one
value at a time on a 1.47" screen. It was built for a Raspberry Pi running OpenPlotter that is both
the WiFi access point and the Signal K server.

### Goals

- Show magnetic heading, true heading and position, with the number of satellites used.
- Show live technical information to anyone curious about the device.
- Never present old data as current.
- Say what is missing when a value can't be shown.
- Start and recover without user action, in whatever order the board, WiFi and server come up.
- Need no server address when the server can be discovered or is the WiFi gateway.

### Not covered

- Being the only means of navigation.
- Sending data to Signal K. The device sends only its subscription.
- Servers that require a login or an encrypted connection.
- Changing settings on the device, except brightness. Other settings are compiled in.
- Updating over WiFi, battery operation, sleep modes, or automatic dimming.

## 2. User interface

The screen is used in landscape, 320 x 172 pixels. The backlight is
10, 40, 70 or 100%, initially 70% (BTN-4).

### 2.1 Startup screen

Shown from power-on until the first Signal K connection, and never again until restart.

```
SIGNAL K DISPLAY                   SIGNAL K DISPLAY
WiFi     <ssid>                    WiFi     <ssid>
Attempt  2                         Signal   -61 dBm
Error    201 NO_AP_FOUND           IP       10.10.10.42
                                   Server   searching...
Uptime   14 s                      Uptime   19 s
   (before WiFi is up)                (WiFi is up)
```

- **UI-1** Refreshes at least once a second, so the uptime counts visibly.
- **UI-2** Before WiFi is up, shows the attempt count and the last failure as number and name, or
  `none`. Disconnects caused by the device's own retries are not shown as errors.
- **UI-3** Once WiFi is up, shows signal strength, own address, and the server address or
  `searching...`.

### 2.2 Data screens

```
+----------+----------+---------+---+   +----------+----------+---------+---+
|   HDM    |   HDG    |   POS   | * |   |   HDM    |   HDG    |   POS   | * |
|                                   |   |      59 °  26.250' N              |
|               047 °               |   |     024 °  45.120' E              |
|          Variation 8.4 E          |   |           9 satellites            |
+-----------------------------------+   +-----------------------------------+
                                                              * = gear icon
```

| Tab | Shows | Needs | Tab colour | LED |
| --- | --- | --- | --- | --- |
| HDM | Magnetic heading | heading | Cyan | Blue |
| HDG | Magnetic heading plus variation | heading and variation | White | White |
| POS | Latitude, longitude and satellites used | position | Yellow | Yellow |
| Info (gear) | Technical information | nothing | Green | Off |

- **UI-4** HDM is selected at power-on. The selection is not remembered.
- **UI-5** Headings are whole degrees, three digits, `000` to `359`. A value that rounds to 360
  shows as `000`.
- **UI-6** Positions are degrees and decimal minutes with three decimals and a hemisphere letter.
  Latitude has two degree digits and longitude three. Rounding never produces `60.000'`.
- **UI-7** When the selected tab lacks fresh data it shows a grey `---` and no units.
- **UI-8** The bottom line shows the first of these that applies:

| Condition | Text | Colour |
| --- | --- | --- |
| Button held to change brightness | `Brightness 40%` | White |
| No WiFi | `WiFi: connecting to <ssid>` | Orange |
| No server connection | `Signal K: connecting to <server>` | Orange |
| Tab has no fresh data | `Signal K: no heading data` (or `variation`, `position`) | Orange |
| HDM or HDG, variation is fresh | `Variation 8.4 E` | Green |
| POS, satellite count is fresh | `9 satellites` (`1 satellite`) | Green |
| Info | `ESP32-S3   240 MHz   16 MB` | Grey |
| Otherwise | `<server>` | Green |

- **UI-9** On HDG, a missing heading is reported before a missing variation.
- **UI-10** The info tab reads all its values together once a second, and only while it is shown.
  Its values stay on screen without WiFi or a server; those that need WiFi show `---`.
- **UI-11** The screen is redrawn only when the tab, value or bottom line changes.
- **UI-12** The info tab counts messages and lost server connections from power-on, whichever tab is
  shown. The rate is the average of the last 5 complete seconds. The
  [info tab design](2026-12-30-info-tab-design.md) defines each value.

### 2.3 Button

- **BTN-1** Pressing BOOT briefly selects the next tab, wrapping after the info tab, and
  changes the LED to match.
- **BTN-2** A press shorter than 0.7 s acts on release, once the contact has been steady for 30 ms.
  One press advances one tab; contact bounce is ignored.
- **BTN-3** It also works during startup: the LED changes at once and the tab is selected when the
  data screens appear.
- **BTN-4** Holding BOOT steps the brightness of the screen and LED after 0.7 s and then every 0.8 s:
  70, 100, 10, 40, 70% and so on. Letting go keeps the level and never changes the tab.
- **BTN-5** The level is saved on release if it changed, and applied before the first image after a
  restart. 70% is used if nothing valid is saved.

### 2.4 WiFi scan mode

- **SCN-1** With an empty `WIFI_SSID` the device only scans for networks, about every 10 seconds.
  It shows the first six with signal strength and logs them all. The button does nothing.

## 3. Data

All values come from the Signal K context `vessels.self`.

| Path | Unit received | Handling | Too old after |
| --- | --- | --- | --- |
| `navigation.headingMagnetic` | radians | converted to degrees | 5 s |
| `navigation.magneticVariation` | radians, east positive | converted to degrees | 60 s |
| `navigation.position` | degrees | used as received | 5 s |
| `navigation.gnss.satellites` | count | satellites used in the fix, not in view | 5 s |

- **DAT-1** The device subscribes to exactly these paths after every connection, with policy
  `instant` and a minimum period of 200 ms. It connects with `subscribe=none`, so nothing else is
  streamed.
- **DAT-2** A value is fresh only while the server is connected and the value is younger than its
  limit. Age counts from arrival at the device; Signal K timestamps are not used.
- **DAT-3** When a value goes stale the screen updates by itself, without waiting for a message.
- **DAT-4** A null or malformed heading or position clears that value at once.
- **DAT-5** A null or malformed variation is ignored and the last good one kept until it is too
  old. Reason: a GPS without variation data publishes nulls alongside the real source.
- **DAT-9** A null or malformed satellite count is ignored and the last good one kept until it is too
  old, as another GPS may publish nulls. POS shows the position with or without a count.
- **DAT-6** True heading is calculated here. `navigation.headingTrue` is not read.
- **DAT-7** If several sources publish a path, the latest message wins.
- **DAT-8** Messages over 8192 bytes are dropped. Invalid JSON is logged and ignored.

## 4. Connections

### 4.1 WiFi

- **NET-1** Each attempt gets 8 seconds to obtain an address, then a new one starts. Attempts
  continue indefinitely. The library's auto-reconnect is off, because it gives up on some errors,
  such as when the access point starts after the board.
- **NET-2** After losing an established connection, retry after 1 second. The server is then looked
  up again from the start.
- **NET-3** WPA is accepted as well as WPA2, because the OpenPlotter access point used here only
  offers WPA.
- **NET-4** Transmit power is 8.5 dBm. At full power the board could not connect close to the access
  point.

### 4.2 Finding and keeping the server

```
WiFi up
  |
  v
SIGNALK_HOST set? --yes--> use it ------------------------+
  | no                                                    |
  v                                                       v
mDNS: _signalk-ws._tcp --found--> use first result --> connect --> subscribe
  | not found (about 3 s)                                 ^  |
  +-----------------> use WiFi gateway -------------------+  |
                                                             |
  never connected: wait 2 s, then try the other method  <----+
  connection lost: wait 2 s, then try the same server   <----+
```

- **NET-5** The address is `ws://<server>:<port>/signalk/v1/stream?subscribe=none`. The port is
  the advertised one for a server found by mDNS, and `SIGNALK_PORT` for a configured server or the
  gateway.
- **NET-6** A connection attempt is abandoned after 15 seconds at the latest.
- **NET-7** If a discovered server never answers, the next attempt goes to the gateway, then back to
  mDNS, and so on. A configured `SIGNALK_HOST` is always the only server tried.
- **NET-8** After a lost connection the same server and port are tried first. If that fails, NET-7 applies.
- **NET-9** A silent server is detected by a ping every 10 seconds with a 5 second reply limit. Until
  then, DAT-2 already blanks heading and position after 5 seconds.

## 5. Settings

Settings are compile-time values in `include/secrets.h`. The [README](../../../README.md#setup) lists
them.

- **SEC-1** `secrets.h`, build output and flash dumps are ignored by git. The WiFi password is in the
  built firmware in plain form, so binaries from a configured board must not be shared.

## 6. Software design

One application file, `src/main.cpp`, plus display wiring in `include/display.h` and counting and
formatting for the info tab in `include/stats.h`, and button timing in `include/button.h`.

```
button interrupt ---+
WiFi callbacks -----+--> queue --> main task --> state --> draw --> screen
WebSocket task -----+   (32)       (owns all state)
mDNS lookup task ---+                ^
                                     +-- deadlines: retries, debounce, hold, data going stale
```

- **SW-1** Only the main task changes application state or draws. Everything else posts events.
- **SW-2** The main task sleeps until an event or the nearest deadline. It does not poll.
- **SW-3** When the queue is full, data messages are dropped at once, since another follows soon.
  Other task events wait up to 1 second for space.
- **SW-4** Every server connection has a number. Events from an earlier connection are discarded.
- **SW-5** The mDNS query blocks, so it runs in its own short-lived task, one at a time.
- **SW-6** Drawing goes to an off-screen 16-bit image in PSRAM and is sent in one go, to avoid
  flicker.
- **SW-7** Logging never blocks when no computer is reading the USB port.

### Hardware

| Function | GPIO |
| --- | --- |
| LCD MOSI / SCLK / CS / DC / RST | 45 / 40 / 42 / 41 / 39 |
| LCD backlight | 46 (48 on the non-B board, untested) |
| RGB LED | 38 |
| BOOT button | 0, active low |

The display controller is an ST7789, driven by SPI at 40 MHz. LED colours use equal red and green,
because the LED's red/green order is undocumented.

### Build

PlatformIO with the Arduino framework, pioarduino platform 55.03.39, LovyanGFX 1.3.3, ArduinoJson
7.4.3, and an unmodified copy of Espressif's WebSocket client 1.9.0 in `lib/`, because it is not
packaged for PlatformIO. The build on 2026-12-30 succeeded, using 1,217,171 bytes of flash (18.6% of
the app partition) and 52,920 bytes of static RAM (16.1%).

## 7. Known gaps

Found by reading the code. G-2, about the port advertised by mDNS, has been fixed.

| # | Gap | Effect |
| --- | --- | --- |
| G-1 | An empty server name is shown while searching again after startup | Bottom line reads `Signal K: connecting to ` with nothing after it |
| G-3 | DAT-4 and DAT-7 together: a second source sending null headings or positions clears the good value | The value flickers to `---`. Variation is already protected (DAT-5) |
| G-4 | Closing a connection waits for the WebSocket task to finish | The screen and button can freeze briefly while a failing connection is abandoned |
| G-5 | Age is a 32-bit millisecond count, and stale values are kept in memory | A value unused for 49.7 days could look fresh again for its limit (5 or 60 s), if the board stays on and connected |
| G-6 | Messages split into several WebSocket frames are not reassembled | Such a message is lost. Pieces of a single frame are handled |
| G-7 | There are no automated tests | Everything in this document relies on review and trying it on the board |

## 8. Checks on the board

A manual pass covering the main behaviour. Not run for this document.

| # | Do | Expect | Covers |
| --- | --- | --- | --- |
| 1 | Power the board before the access point | Attempts count up, then it connects unaided | UI-2, NET-1 |
| 2 | Leave `SIGNALK_HOST` empty | Server is found, HDM appears | NET-5, NET-7 |
| 3 | Press BOOT briefly five times | HDG, POS, info, HDM, HDG; LED follows | BTN-1, BTN-2 |
| 4 | Compare all tabs with the server's data browser | Values match; HDG = HDM + variation | UI-5, UI-6, DAT-6 |
| 5 | Stop the heading source only | HDM and HDG show `---` within about 5 s, POS keeps working | DAT-2, DAT-3 |
| 6 | Stop the variation source only | HDG shows `---` within about 60 s, HDM keeps working | DAT-2, UI-8 |
| 7 | Restart the Signal K server | `---` at once, then recovery | NET-8 |
| 8 | Restart the access point | WiFi message, then recovery | NET-2 |
| 9 | Build with an empty `WIFI_SSID` | Network list | SCN-1 |
| 10 | Compare the POS satellite count with the data browser, then stop that source only | Count matches; within about 5 s the server address replaces it | DAT-9, UI-8 |
| 11 | Open the info tab, then restart the Signal K server | Values change every second; Drops rises by one | UI-10, UI-12 |
| 12 | Hold BOOT through all levels, let go at another level, restart | Screen and LED step together, tab stays, level is kept | BTN-4, BTN-5 |
| 13 | On a network where mDNS finds the server, leave `SIGNALK_HOST` empty and build with a wrong `SIGNALK_PORT` | A server found by mDNS still connects | NET-5 |

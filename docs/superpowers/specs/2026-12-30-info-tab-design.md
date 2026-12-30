# Info tab: design

Status: waiting for approval. Items marked *(call)* were chosen by Claude, not requested.

## Why

A curious customer looking at the display should be able to see what is going on inside it. The
numbers change while they watch. It also helps when something goes wrong, but that comes second.

**Goals:** a fourth, narrower tab, placed last, with live technical information; WiFi signal moves
there from POS.

**Not included:** graphs, history, settings, extra pages, or totals that survive a restart.

**It fails if** the numbers flicker, freeze when boat data stops, or make the other tabs harder to
read.

## Screen

```
|    HDM     |    HDG     |    POS     | ⚙ |
|  Updates  4 /s        Signal   -58 dBm   |
|  Total    18240       Channel  6         |
|  Uptime   1h 16m      Chip     47 °C     |
|  Drops    0           Memory   82% free  |
|  Server   10.42.0.1                      |
|        ESP32-S3   240 MHz   16 MB        |
```

- **Tab:** a gear about 18 px wide with 10 px of padding each side, so 38 px in all. The other three
  tabs are 94 px each. The gear has eight teeth and a hole, and is drawn from simple shapes.
- **Tab colours:** light grey on the dark tab; green with the coloured strip when selected *(call)*.
- **LED:** off on this tab, because its reliable colours are taken *(call)*.
- **Button:** BOOT goes HDM, HDG, POS, info, then HDM again.

| Value | Meaning |
| --- | --- |
| Updates | Signal K data messages per second, averaged over the last 5 seconds so it is steady *(call)* |
| Total | Data messages received since power-on |
| Uptime | Time since power-on: `16m 05s`, `1h 16m` or `3d 4h` *(call)*. Must not wrap after 49.7 days |
| Drops | Established server connections lost since power-on, including those lost with WiFi |
| Signal, Channel | Current WiFi connection; `---` without WiFi |
| Chip | Temperature inside the chip, which is warmer than the air around it |
| Memory | Free share of the chip's internal memory |
| Server | Signal K server address; `---` when not known |

- Messages are counted on every tab, not only while this one is open.
- The bottom line shows the hardware in grey *(call)*. If WiFi or the server is lost, the usual
  orange message replaces it. The numbers stay on screen and keep updating.

## Changes to the other tabs

- POS shows `9 satellites`, without the signal.
- When HDM has no variation, or POS has no satellite count, the bottom line shows only the server
  address.
- The startup screen still shows the signal.

## Approaches

| Way to update | Trade-off |
| --- | --- |
| **Once a second, all together (chosen)** | Readable, and keeps moving when boat data stops |
| On every message | Livelier, but flickers and then freezes when data stops |
| Once a second plus a graph | Eye-catching, but costs two rows and would mostly be a flat line |

Text tab `SYS` was replaced by the gear at the user's request.

## Constraints

- The device still sleeps between events. The once-a-second wake-up runs only while this tab is open.
- No new libraries or image files. No new Signal K subscriptions.

## Checks

The project has no automated tests, so: build, flash, read the log, then look at the board.

1. BOOT cycles through all four tabs. The labels and gear are centred, and the LED is off on info.
2. The numbers change about once a second without flicker, and nothing overlaps.
3. Stop the Signal K server: orange message, Updates falls to 0, Drops rises by one, uptime runs on.
4. Turn off WiFi: Signal and Channel show `---`, then everything recovers.
5. HDM, HDG and POS show no WiFi signal.

## Left to the builder

Exact positions, fonts and gear proportions, and how messages are counted. The README and main
specification are updated in the same change.

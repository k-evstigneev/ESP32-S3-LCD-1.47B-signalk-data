# Signal K display for the Waveshare ESP32-S3-LCD-1.47B

A small WiFi instrument for a boat. It joins your network, reads navigation data from a
[Signal K](https://signalk.org) server and shows it on the board's 1.47" screen.

It was built for a Raspberry Pi running OpenPlotter, with the Pi acting as both the WiFi access
point and the Signal K server.

## Screens

Tabs along the top show all the screens. Press the **BOOT** button briefly to go to the next one;
the board's LED changes colour with it.

Hold the button to change the brightness of the screen and LED. It steps through 10, 40, 70 and 100%
until you let go, and is remembered after a restart. Don't hold the button while switching the board
on: that starts its firmware-loading mode.

| Tab | Shows | Signal K path | LED |
| --- | --- | --- | --- |
| HDM | Magnetic heading | `navigation.headingMagnetic` | Blue |
| HDG | True heading: magnetic heading corrected for variation | the above and `navigation.magneticVariation` | White |
| POS | Position in degrees and decimal minutes, and the number of satellites used | `navigation.position` and `navigation.gnss.satellites` | Yellow |
| Gear | Live technical information, refreshed every second | | Off |

The bottom line shows the magnetic variation on HDM and HDG, and the number of satellites on
POS. Without variation data on HDM, or a satellite count on POS, it shows the server address. If
something is wrong, it says what is missing instead.

The gear tab shows:

| Value | Meaning |
| --- | --- |
| Upd, Total | Signal K data messages per second (average of the last 5 seconds) and since power-on |
| Uptime | Time since power-on |
| Drops | Server connections lost since power-on |
| Signal, Channel | WiFi signal strength and channel |
| Chip | Temperature inside the chip, which is warmer than the air around it |
| Memory | Free share of the chip's internal memory |
| Server | Signal K server address |

Old data is never left on screen: a heading or position older than 5 seconds, or a variation older
than 60 seconds, is replaced by `---`. A satellite count older than 5 seconds is removed. HDM keeps
working without variation, and POS without a satellite count.

While starting, the display shows WiFi, server and uptime details until it reaches Signal K.

> This is a hobby project. Don't rely on it as your only means of navigation.

## What you need

- Waveshare **ESP32-S3-LCD-1.47B** (16 MB flash, 8 MB PSRAM). On the version without the "B" the
  backlight is on another pin: change `pin_bl` in `include/display.h` from 46 to 48. That version
  has not been tested.
- [PlatformIO](https://platformio.org)
- A Signal K server that allows reading without a login

## Setup

1. Get the code and create your settings file:

   ```sh
   git clone https://github.com/k-evstigneev/ESP32-S3-LCD-1.47B-signalk-data.git
   cd ESP32-S3-LCD-1.47B-signalk-data
   cp include/secrets.example.h include/secrets.h
   ```

2. Fill in `include/secrets.h`:

   | Setting | Meaning |
   | --- | --- |
   | `WIFI_SSID`, `WIFI_PASSWORD` | Your WiFi network. With an empty SSID the board only lists nearby networks, as a hardware test. |
   | `SIGNALK_HOST` | Server address. Leave empty to find it automatically by mDNS, then try the WiFi gateway. |
   | `SIGNALK_PORT` | Server port, normally 3000. A server found by mDNS is used on the port it advertises instead. |

### Keep your password private

`include/secrets.h` is ignored by git. The password is also compiled into the firmware, so don't
share built `.bin` files or flash dumps from a configured board.

## Build and flash

Install PlatformIO first: `brew install platformio` on a Mac, or see its
[installation guide](https://docs.platformio.org/en/latest/core/installation/index.html). If you use
its VS Code extension and `pio` is not found, add `~/.platformio/penv/bin` to your `PATH`.

Run these in the project folder, with the board connected by USB:

| To | Run |
| --- | --- |
| Build only, no board needed | `pio run` |
| Build and flash | `pio run -t upload` |
| Watch the log (Ctrl+C to quit) | `pio device monitor` |
| Build, flash and watch the log | `pio run -t upload -t monitor` |
| List connected boards | `pio device list` |
| Delete the build output | `pio run -t clean` |

The first build also downloads the compiler and libraries, so it needs internet access.

- **Wrong port chosen:** add `--upload-port <port>`, using a port from `pio device list`.
- **Board not found or flashing fails:** hold BOOT, press and release RESET, let go of BOOT, then
  flash again. Press RESET afterwards if the screen stays blank.

Flashing replaces the firmware that came with the board. To keep a copy, install
[esptool](https://docs.espressif.com/projects/esptool/) and run this before the first flash:

```sh
mkdir -p firmware-backup
esptool --chip esp32s3 read-flash 0 0x1000000 firmware-backup/original.bin
```

## How it works

The app is event-driven and reconnects by itself after losing WiFi or the server. The
[specification](docs/superpowers/specs/2026-12-30-signalk-display-design.md) describes its exact
behaviour, internal design, pins and known gaps.

| Path | Contents |
| --- | --- |
| `src/main.cpp` | The application |
| `include/display.h` | Display pins and settings |
| `include/button.h` | Short press and hold detection, brightness levels |
| `include/stats.h` | Message rate and uptime formatting for the gear tab |
| `include/secrets.example.h` | Settings template |
| `docs/superpowers/specs/2026-12-30-signalk-display-design.md` | Specification |
| `lib/esp_websocket_client/` | Unmodified copy of Espressif's WebSocket client 1.9.0 |

### WiFi range

Transmit power is limited to 8.5 dBm, because the board could not connect at full power close to the
access point. If range is a problem, raise it in `connectWifi()`.

## Third-party code

`lib/esp_websocket_client` is by Espressif Systems, under the Apache License 2.0 (see the `LICENSE`
file there). PlatformIO downloads [LovyanGFX](https://github.com/lovyan03/LovyanGFX) and
[ArduinoJson](https://arduinojson.org) when building.

<div align="center">

# Round Gauge

**Twenty faces, live engine data and an offline map on a round screen beside the air vent.**

![License: MIT](https://img.shields.io/badge/license-MIT-ff4fa3)
![ESP32-S3](https://img.shields.io/badge/ESP32--S3-ESP--IDF_6.1-ff7a3d)
![LVGL 9.4](https://img.shields.io/badge/LVGL-9.4-7a3df0)
[![Companion app: Android 13+ and iOS 16.4+](https://img.shields.io/badge/companion_app-Android_13%2B_and_iOS_16.4%2B-12a5b8)](https://github.com/zhengnanli/round-gauge-companion)
![Map: OpenStreetMap](https://img.shields.io/badge/map-OpenStreetMap-1b6fa8)

<img src="docs/hero.jpg" alt="The gauge beside an air vent, with the map in the Vice style" width="100%">

<sub>3D render with a screen picture drawn by the gauge's own code. The mount is not part of this project.</sub>

</div>

Round Gauge runs on the [Waveshare ESP32-S3-Touch-AMOLED-1.75](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75),
a board with a round screen of 466 x 466 pixels. It reads the car through a Bluetooth LE OBD adapter. Its
[companion app for Android and iPhone](https://github.com/zhengnanli/round-gauge-companion) sends the position, and is an offline navigator of its own.

<div align="center">

<img src="docs/demo.webp" alt="The gauge in a car: countdown, map in changing themes, nine other faces, a turn, and Mission passed" width="400">

<sub>Filmed in a car, with the built-in [demo](#use): a simulated drive. Stabilized and shortened to 35 seconds.</sub>

</div>

[Faces](#faces) · [Map](#map) · [Install](#install) · [Use](#use) · [Companion app](#companion-app) · [Development](#development)

## Faces

<div align="center">

<img src="docs/faces.webp" alt="A swipe through all twenty faces" width="360">

<sub>Swipe to change the face. The picture follows the finger.</sub>

<img src="docs/preview.webp" alt="The twenty faces" width="100%">

<img src="docs/moods.webp" alt="The water in a bend, red when too fast, with a face when parked, and asleep; the dial with the tires" width="100%">

<sub>The water face and the white dial change with what the car does.</sub>

</div>

| Feature | Description |
|---|---|
| **Live engine data** | Speed, engine speed, boost, gear, temperatures, fuel, battery and more |
| **Tires** | The pressure of each tire, with a warning when one is low (Ford) |
| **Water** | It rises with the speed, stays level in a bend, and turns red above the speed limit. When the car is parked, a face swims in it. It looks around, laughs, and falls asleep after a minute. A bump, such as a door that closes, wakes it |
| **Chrome** | The metal ring turns green while the engine slows the car, and red above the limit |
| **White dial** | At standstill the yellow middle shows the four tires |
| **Timer** | 0 to 60 mph and the way to a stop |
| **At the goal** | "Mission passed", with the name of the place |
| **G meter** | From the accelerometer of the board. Tap it to set it to zero |
| **Your units** | km/h, °C and kPa, or mph, °F and psi. A change on the gauge or in the app changes both |
| **Any position** | Four rotations, or automatic by gravity |
| **Clock** | The phone sets it |

## Map

<div align="center">

| Night | Vice | Day |
|:---:|:---:|:---:|
| <img src="docs/map-night.webp" alt="Map in the Night style" width="260"> | <img src="docs/map-vice.webp" alt="Map in the Vice style" width="260"> | <img src="docs/map-day.webp" alt="Map in the Day style" width="260"> |

<sub>The demo drive in San Francisco. Tap the map to change its theme. The pictures come from the simulator, at 20 frames per second; the board draws about 30.</sub>

</div>

<div align="center">

<img src="docs/navigation.webp" alt="The lanes of a turn, an exit with its number, the sign for too much speed, and the timer" width="100%">

<img src="docs/themes.webp" alt="The map in all nineteen themes" width="100%">

<sub>Navigation, the timer, and the nineteen themes.</sub>

</div>

- **Offline:** the roads come from an SD card. Northern California takes 413 MB.
- **Open format:** the gauge reads standard [PMTiles](https://docs.protomaps.com/pmtiles/) files with OpenStreetMap data. A script makes them for your region.
- **Places:** signs for banks, food, gas, chargers, stores, hospitals and more. Your home stays at the rim when it is out of view.
- **On the road:** the arrow follows the road under the car, and turns smoothly between two positions.
- **Same scale as the phone:** zoom in the app, and the gauge shows the same width of ground.
- **Exits** have a yellow tab with their number. Far from the next turn, the gauge says which road to stay on.
- **The route** begins at the car: the part behind you goes away. After a wrong turn, the new one comes from the phone.
- **Themes:** nineteen, the same as in the app. A tap on the map takes the next one, also without the phone. A change on the gauge or in the app changes both.
- **Fallback:** where the card has no map, the phone sends the roads.
- **With the app:** the next turn and its lanes, the speed limit, the name of the area, the song and calls. The speed is a black sign and the limit a white one. The speed turns red above the limit.
- **Low fuel:** below 12 % the number turns red and the gauge offers the way to the nearest gas station. One tap starts it on the phone.

<div align="center">
<img src="docs/dashboard.jpg" alt="The gauge beside an air vent, with the Vice face" width="100%">
<sub>3D render with a screen picture drawn by the gauge's own code.</sub>
</div>

## What you need

| Part | Notes |
|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.75 | The version without satellite receiver is enough |
| Bluetooth LE OBD adapter | Made for the Vgate iCar Pro 2S. Others that speak ELM327 over Bluetooth LE may work |
| microSD card, FAT32 | Optional, for the offline map |
| Android phone or iPhone with the [companion app](https://github.com/zhengnanli/round-gauge-companion) | Optional, for the position and the navigation |

It was made for a 2025 Ford Mustang EcoBoost. Standard values such as speed, engine speed and temperatures should work with
other cars. The tire pressures, the transmission temperature and the gear lever use Ford requests (`main/obd.c`).

**Another car?** Clone this repository and tell your coding agent:

> Read AGENTS.md, then adapt this gauge to my car, a *year, make, model and engine*. Only read from the car, and show me each value before you trust it.

## Install

You need [ESP-IDF 6.1](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/).
In a shell where it is loaded:

```sh
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash
```

`tools/install.sh` does the last two steps, then checks that the board starts without errors.

Without ESP-IDF, take `round-gauge-1.4.0.bin` of the [latest release](https://github.com/zhengnanli/round-gauge/releases/latest), and write it with
[esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/). It also resets the settings of the gauge and removes the paired phones:

```sh
esptool --chip esp32s3 -p /dev/ttyACM0 write-flash 0x0 round-gauge-1.4.0.bin
```

What changed: [CHANGELOG.md](CHANGELOG.md).

To go back to the factory demo, write the `FactoryOnly` image from the
[Waveshare repository](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75) at offset 0x0.

## Use

| Action | Result |
|---|---|
| Swipe left or right | Next or previous face |
| Swipe down, or press and hold | Settings: units, rotation, brightness, Bluetooth |
| Tap the map | Next theme, here and in the app |
| Tap the G meter | Set it to zero, at standstill |
| Tap a note | Close it; on "Low fuel" also start the way to a gas station |

| Button | Once | Twice | Long |
|---|---|---|---|
| BOOT | Next face | Switch units | Reconnect to the adapter |
| PWR | Screen on or off | Brightness 100, 60, 30, 10% | Not used by the gauge |
| Both together | Start or stop the demo | | |

**Demo:** press BOOT and PWR briefly at the same time, or use "Demo on the gauge" in the menu of the companion app. The gauge counts down from 10
and then shows a simulated drive of 2.3 minutes in San Francisco: on the map, on all other faces in turn, and again on the map up to the goal, where
"Mission passed" appears. The map changes its theme each 10 seconds; at the end of the demo yours is back. Then it starts again. The companion app shows the same drive at the same time. It needs no car and no phone; the map needs a file of the city on the SD card. The log, the best times and the last position stay
as they are. The demo hides the real speed of the car.

**Adapter:** the gauge looks for an adapter named `IOS-Vlink`. For another one, open Settings, Bluetooth,
Scan, and tap it. Most adapters accept one connection, so close other OBD apps first.

**Phone:** pair it once. In the companion app, choose "Pair a gauge", tap the gauge, and then tap "Pair" on the gauge. The gauge knows up to four phones
and refuses all others. When it has a phone already, open Settings, Phone on the gauge first: a new phone can ask only while that page is open.
To unpair, use the app, or tap "Unpair" twice on that page.

**Timer:** the last face times 0 to 60 mph (0 to 100 km/h) and measures the way to a stop from that speed. It keeps the best
of each. The speed comes from the car in whole km/h, a few times a second, so the times are not exact. Use it on a closed course.

## Log of the drives

With an SD card in the board, the gauge writes a CSV file for each drive to the folder `logs`: two rows a second with the time, the position,
the readings of the car and the G forces. When all files together reach 256 MB, the oldest go.
Copy them over the USB-C cable, without taking the card out (needs `pip install pyserial`):

```sh
tools/get_logs.py ~/drives          # all that are not there yet
tools/get_logs.py ~/drives --last 1 # the newest
tools/get_logs.py --list
```

The files hold the places you drove to. They leave the gauge only over USB, or with the card.

## Map files

The board has no satellite receiver. The position comes from the phone, and the roads from the SD card.

1. Make the map files. The script downloads OpenStreetMap data from [Geofabrik](https://download.geofabrik.de)
   and converts them with [Planetiler](https://github.com/onthegomap/planetiler) (needs Java 21):

   ```sh
   tools/make_map.sh ~/maps us/california/norcal europe/monaco
   ```

2. Copy the `.pmtiles` files to the top folder of a FAT32 card, up to 8 files of at most 2 GB each. As an
   example, Northern California, with San Francisco, takes 413 MB. Put the card into the board and restart it.
   Files from an older version of the script have no places: make them again.

The files that [`tools/make_map.sh` of the companion app](https://github.com/zhengnanli/round-gauge-companion#maps) makes for the phone work on the card too.

Any [PMTiles](https://docs.protomaps.com/pmtiles/) file works that has vector tiles at zoom 14 with the
[OpenMapTiles](https://openmaptiles.org/schema/) layers, plain or gzip.

Without a card, or outside its maps, the phone sends the roads over Bluetooth: from its own files, or else from
[OpenFreeMap](https://openfreemap.org).

## Companion app

The companion app, **[Round Gauge Companion](https://github.com/zhengnanli/round-gauge-companion)** for Android and iPhone, has its own repository, with instructions to install it. It sends the
position, the time and your home to the gauge. It is also a navigator with an offline map, search, a voice and themes. During
navigation the map of the gauge shows the route as a line, and the next turn with its distance and street.

**Privacy:** the gauge remembers the last position and shows it until the phone connects. With a paired phone, it
refuses the messages of all others and sends them no data of the car. Until the first phone is paired, any device nearby can send it a map, also an older
version of the app. The pairing does not encrypt the connection: a radio receiver near the car can read it.

## Development

| Path | Content |
|---|---|
| `main/gauge_ui.c`, `main/slide.c`, `main/face_*.c` | Faces and the change between them (LVGL 9.4) |
| `main/art.h`, `main/assets/` | The pictures of the faces, in their own part of the flash |
| `main/map.c`, `main/raster.c`, `main/fetch.c` | Drawing of the map |
| `main/card.c`, `main/mvt.c` | PMTiles files and vector tiles |
| `main/phone_link.c`, `main/map.h` | Bluetooth service for the phone, and its messages |
| `main/pairing.c` | Which phones may use the gauge |
| `main/ble_link.c`, `main/obd.c` | Adapter link, ELM327 commands |
| `main/display.c`, `main/rotate.c`, `main/sensors.c` | Panel, rotation, accelerometer, clock |
| `main/trip.c`, `main/sprint.c`, `main/notes.c`, `main/demo.c` | Log of the drives, timer, notes, demo |
| `sim/` | The same user interface on the computer, and the tests |

```sh
tools/test.sh                          # all tests that need no board; run idf.py build once before. Needs GCC 15, Clang 19, or newer
tools/fake_adapter.py                  # pose as the OBD adapter, with a simulated drive (Linux, BlueZ)
tools/demo_drive.py                    # pose as the phone (Linux, BlueZ)
tools/screenshot.py out.ppm "F 8"      # show face 8 and save what the panel shows
tools/ask_car.py 7E0 010C              # ask the car something over USB. It only reads; see AGENTS.md
tools/send.py time "U 1" "M 2"         # commands over USB; run_line() in main/main.c lists them
tools/make_art.py; tools/make_fonts.sh # build the pictures and the fonts
tools/make_blips.py                    # the signs of the places
tools/make_car.py                      # the Mustang on the map
tools/make_showcase.py                 # the pictures of the faces and the map on this page
blender -b --factory-startup -P tools/render_vent.py -- screen.png out.png 1600 110 close
```

The clock chip keeps the time while the board has power from USB or from a battery at its battery connector.
The phone sets it at each connection.

Plain `malloc` takes the external memory. The Bluetooth controller needs a block of 30 KB of internal memory at
start; without it the board restarts again and again. `tools/install.sh` finds such a build.

## License

[MIT](LICENSE). The fonts and other parts have their own licenses: [THIRD_PARTY.md](THIRD_PARTY.md).
Map data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright).

The project has no connection with Ford, Google, Waveshare or Vgate. Do not operate it while you drive.

# Changes

## 1.4.0 (December 31, 2026)

- The firmware does the same as 1.3.0. The gauge and the [companion app](https://github.com/zhengnanli/round-gauge-companion) have the same number from now on.
- The companion app is for Android and the iPhone now.

## 1.3.0 (December 31, 2026)

- Three new faces, now twenty. Water that rises with the speed and moves with the accelerometer, a chrome ring with a bar for boost and vacuum, and a white dial with the tires in its middle at standstill.
- The water turns red above the speed limit and says by how much. When the car is parked, a face swims in it. It looks around, laughs, falls asleep, and wakes up from a bump, such as a door that closes.
- The position of the gear lever, with a request that 2024 and newer Mustangs answer. It was not tried on the car of this project yet.
- On the map the speed is a black sign and the limit a white one, with the word LIMIT above the number. Before, both were white. The companion apps get the same signs in the same order.
- The route has a new color in all 19 themes. Its contrast to the ground is at least 8 to 1, where the lowest was 3.9 to 1, and it looks different from all roads, also for color-blind drivers. The companion apps have the same colors.
- A drive that the phone replays can run up to 8 times faster or pause (from version 1.3.0 of the apps). The car on the map keeps up, and the number is still the speed of the drive.
- The number of the fuel is red below 12 %.
- `AGENTS.md` tells coding agents how to adapt the gauge to another car, and `tools/ask_car.py` asks the car over USB. The gauge passes on only requests that read.

## 1.2.0 (December 31, 2026)

- Phones can be paired and unpaired, on the gauge (Settings, Phone) and in the companion apps (from version 1.2.0). The gauge asks before it takes a new phone, knows up to four, and refuses all others. Until the first one is paired, it works with any phone as before.
- The map shows a Mustang instead of the arrow when you choose it in the companion app (from version 1.1.2). The gauge remembers it.
- A warning over all faces for a hot engine, a low tire and a low battery, and not only on the faces that show them. The note for low fuel comes after a call instead of getting lost.

## 1.1.0 (December 28, 2026)

- A demo: all faces in turn, with a simulated drive in San Francisco up to the goal, and the companion app shows the same drive at the same time. Both buttons together start and stop it, or the companion app (from version 1.0.3).
- The units are the same on the gauge and in the companion app (from version 1.0.3). A change on one changes the other; when they connect, the phone decides.
- All nineteen themes of the app are on the gauge. A tap on the map takes the next one, and the app takes it too (from version 1.0.3).
- Fixed: a swipe in the first seconds after the start could restart the gauge. The map now takes its memory at once.
- Fixed: a few swipes in a row could restart the gauge, because the pictures of the faces took more memory than there was. A change of the face with the BOOT button could restart it too.
- Fixed: stripes during a swipe. The pictures now go to the panel in step with it, about 29 times a second, before 19.
- Fixed: stripes on the moving map and on the way to the settings, in the same way. The map now draws a steady 29 to 30 pictures per second, before 33 to 38. With a quarter turn, or while a note lies over it, it can still show stripes.
- Fixed: the roads of dense cities stayed away. Their squares of the map needed more memory than there was, and after five failures the gauge did not read the card until the next start. The largest now needs 0.7 MB, before 1.9 MB. At a new place the map also draws fewer pictures until the roads are there, which takes 1 to 3 seconds in a city.
- Fixed: after a visit to the settings, a face came in without the marks of its dial at the next swipe.
- The README and `tools/test.sh` say which compilers can build the tests.

## 1.0.0 (December 28, 2026)

The first release.

- Seventeen faces with the data of the car over Bluetooth, and a timer for 0 to 60 mph.
- A map from the SD card or from the [companion app](https://github.com/zhengnanli/round-gauge-companion), with the route, the next turn, lanes, exits and the speed limit.
- The map takes the colors and the scale of the app.
- The speed and the speed limit are two signs of the same size. The speed turns red above the limit.
- The route begins at the car: the driven part goes at once.
- The map draws about 34 pictures per second during navigation, before 13. Both cores draw, blocks of the map come into fast memory by DMA, eight pixels are mixed at once, and parts of the glass that did not change are not sent again.
- Notes for low fuel, calls, songs and the end of a drive.
- A log of the drives on the SD card, which `tools/get_logs.py` reads over USB.

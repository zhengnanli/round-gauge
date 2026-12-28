# Changes

## 1.0.0 (December 28, 2026)

The first release.

- Seventeen faces with the data of the car over Bluetooth, and a timer for 0 to 60 mph.
- A map from the SD card or from the [companion app](https://github.com/zhengnanli/round-gauge-android), with the route, the next turn, lanes, exits and the speed limit.
- The map takes the colors and the scale of the app.
- The speed and the speed limit are two signs of the same size. The speed turns red above the limit.
- The route begins at the car: the driven part goes at once.
- The map draws about 34 pictures per second during navigation, before 13. Both cores draw, blocks of the map come into fast memory by DMA, eight pixels are mixed at once, and parts of the glass that did not change are not sent again.
- Notes for low fuel, calls, songs and the end of a drive.
- A log of the drives on the SD card, which `tools/get_logs.py` reads over USB.

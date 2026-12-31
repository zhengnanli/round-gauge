# Instructions for coding agents

Round Gauge is the firmware of a round car gauge: C, ESP-IDF 6.1, LVGL 9.4, an ESP32-S3 board with a 466 x 466 screen.
It was made for a 2025 Ford Mustang EcoBoost. Most people who ask you for help want it to fit another car. This file says how.

## Rules

- **Only read from the car.** Use the OBD services 01, 09 and 22. Never send a request that writes, resets, clears codes, starts a routine
  or opens another diagnostic session (such as 04, 10, 11, 14, 27, 2E, 2F, 31). `obd_ask()` refuses them. Do not take that check away.
- **Test in a parked car,** or with a second person at the wheel. The driver does not work the computer.
- **A value that you did not see in this car is a guess.** Say so in a comment and to the user. Do not show a number that you did not compare
  with the instruments of the car.
- **Keep private data out of commits, issues and web searches:** the VIN (service 09), the logs of the drives, and the map files of the home region.
- All readings are stored in metric units. `ui_value()` and `ui_unit()` change them for the screen.

## Adapt it to another car

1. Ask the user for the year, the model, the engine, the market, and the name of the OBD adapter.
2. Build the unchanged firmware, install it, and connect it to the car. Speed, engine speed, coolant, fuel, battery and other standard values
   (service 01) should work at once. The adapter is `IOS-Vlink` by default; the user can tap another one in Settings, Bluetooth.
3. Ask the car what it has. The gauge sits on USB and passes the questions on:

   ```sh
   tools/ask_car.py 7E0 0100 0120 0140 0160          # which standard values: one bit each
   tools/ask_car.py 7E0 010C 0105 012F               # engine speed, coolant, fuel
   tools/ask_car.py 726 222800-22281F                # which requests of a range a module answers
   tools/ask_car.py --watch 60 726 222800-22281F     # what changes while somebody works a switch, a door or a light
   ```

4. Find the requests of this make for the rest (tires, transmission, gear lever). [OBDb](https://github.com/OBDb) has a repository for many models:
   look into `signalsets/v3/default.json`, and into its tests for real replies. The addresses of the modules differ: 726 is a body module of Ford.
5. Change the table in `main/obd.c`. A line has the channel, the module, the request, the first byte, the number of bytes, the factor, and what is
   added. Take out what the car does not have: the faces show `--` for it.
6. Change the limits to those of the car:

   | What | Where |
   |---|---|
   | CAN protocol (`ATSP6`: 11 bit, 500 kbit/s; `ATSP0` finds it) | `setup()` in `main/obd.c` |
   | Red engine speed, hot coolant, low tire, low fuel | `main/face.h` |
   | Low battery | `warnings` in `main/notes.c` |
   | Scale of the engine speed, shift lights | `RPM_MAX` and `SHIFT_FIRST` in `main/face_*.c` |
   | Vacuum while the engine brakes. A diesel or an engine without a pressure sensor needs another idea | `BRAKES` in `main/face_chrome.c` |
   | The words MUSTANG and PONY | `main/face_race.c`, `main/face_comic.c` |
   | The car on the map | `tools/make_car.py` |

7. Add the replies of the car to `sim/test_obd.c`, without private data, and to `tools/fake_adapter.py`.
8. Compare each value with the car, at standstill and after a drive. `tools/get_logs.py` copies the logs from the SD card, and `tools/read_log.py` reads them.

Doors, turn signals and lights are not read yet: no request for them is known for the 2024 and newer Mustangs. If you find one with `--watch`,
write down the car, the module, the request and the bit.

## Build and test

```sh
idf.py set-target esp32s3 && idf.py build   # in a shell with ESP-IDF 6.1 loaded. It also downloads LVGL for the tests
tools/test.sh                               # all tests on the computer. Run it after each change
tools/install.sh                            # builds, installs, and checks that the board starts once without errors
tools/screenshot.py out.ppm "F 17"          # what the panel shows. The commands are at run_line() in main/main.c
```

- After you add a `.c` file, run `idf.py reconfigure`: the build finds the files by their names only then.
- The build stops at warnings. Buffers for `snprintf` need room for the longest `int`.
- Look at each face that you change: `tools/test.sh` writes pictures to `sim/out/face<n>_live.ppm`, `_us.ppm` and `_none.ppm` (no data).
- The simulator does not show how fast the board draws. 29 pictures per second are possible. Measure on the board.
- Keep large tables on the heap: `malloc` takes the external memory. The internal memory is almost full, and Bluetooth needs a block of 30 KB at start.

## Add a face

Write `main/face_<name>.c` with a `face_t` at its end, and add it to `main/face.h` and to `faces[]` in `main/gauge_ui.c`. `channels` says what the
car is asked for while the face is visible. Set `LAST` in `sim/sim.c`. `main/face_race.c` is a simple example. `main/face_liquid.c` paints its pixels itself.
Pictures come from `tools/make_art.py`, fonts from `tools/make_fonts.sh`.

## Style

Short C, plain English, comments that say why. The README has no advertising and no claims that nobody measured.

# Third-party parts

In this repository:

| Part | License |
|---|---|
| Inter, Montserrat, Lilita One and Press Start 2P (`tools/fonts`, converted in `main/fonts`) | [SIL Open Font License 1.1](tools/fonts), one file for each font |
| Map tiles in `sim/demo`, and the maps in the pictures in `docs` | Data © OpenStreetMap contributors, [ODbL 1.0](https://opendatacommons.org/licenses/odbl/1-0/). Layers © OpenMapTiles, [CC BY 4.0](https://github.com/openmaptiles/openmaptiles/blob/master/LICENSE.md). Made with `tools/make_map.sh` |
| Demo route (`sim/demo/san_francisco.txt`) | Data © OpenStreetMap contributors, ODbL 1.0 |
| The request for the gear lever in `main/obd.c` | From the [Ford Mustang signal set of OBDb](https://github.com/OBDb/Ford-Mustang), [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |
| Signs of the places (`tools/blips`, converted in `main/blips.h`) | [Maki](https://github.com/mapbox/maki), CC0 1.0; the dollar and the T are from Lilita One |

The build downloads these, with the versions in `dependencies.lock`:

| Part | License |
|---|---|
| ESP-IDF, with NimBLE and FreeRTOS | Apache License 2.0; FreeRTOS: MIT |
| LVGL | MIT |
| Waveshare board support package | Apache License 2.0 |
| Espressif components and what they need (FreeType, libpng, zlib and others) | See the license file of each in `managed_components` |

`tools/make_map.sh` downloads Planetiler (Apache License 2.0). The map files that it makes contain
OpenStreetMap data: if you pass them on, name the OpenStreetMap contributors and the ODbL.

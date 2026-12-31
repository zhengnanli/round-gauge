file(GLOB FACES face_*.c)
file(GLOB FONTS fonts/*.c)
idf_component_register(SRCS main.c display.c rotate.c button.c demo.c gauge_ui.c slide.c settings.c art.c obd.c ble_link.c phone_link.c pairing.c map.c card.c card_mount.c trip.c sprint.c notes.c gunzip.c mvt.c raster.c fetch.c sensors.c ${FACES} ${FONTS}
                       INCLUDE_DIRS .
                       PRIV_REQUIRES bt esp_partition nvs_flash esp_driver_i2c esp_driver_sdmmc fatfs esp_driver_dma esp_mm)

# The pictures have their own place in the flash; "idf.py flash" writes them too.
file(GLOB PICTURES ${COMPONENT_DIR}/assets/*.rgb565)
idf_build_get_property(python PYTHON)
set(ART ${CMAKE_BINARY_DIR}/art.bin)
add_custom_command(OUTPUT ${ART} COMMAND ${python} ${COMPONENT_DIR}/../tools/pack_art.py ${ART}
                   DEPENDS ${PICTURES} ${COMPONENT_DIR}/art.h ${COMPONENT_DIR}/../tools/pack_art.py VERBATIM)
add_custom_target(art ALL DEPENDS ${ART})
esptool_py_flash_to_partition(flash art ${ART})
add_dependencies(flash art)

# The map is drawn for each picture
set_source_files_properties(map.c PROPERTIES COMPILE_OPTIONS "-O3")
set_source_files_properties(raster.c PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math") # not for map.c: it uses NAN

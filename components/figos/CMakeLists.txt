# figOS: the device OS. core/ services, ui/ toolkit, sys/ system UI and the app API (sys/figos.h).
include(${CMAKE_CURRENT_LIST_DIR}/assets/fonts/fonts.cmake)

# The board's own code (design/os/multi-size.md section 3.1): one file implementing core/board.h per board.
idf_build_get_property(figos_board FIGOS_BOARD)
if(figos_board STREQUAL "crowpanel-1.28")
  set(FIGOS_BOARD_SRCS "core/board_crowpanel.c")
elseif(figos_board STREQUAL "waveshare-c6-amoled-2.16")
  set(FIGOS_BOARD_SRCS "core/board_ws_c6_216.c" "core/inject.c" "core/voice_flash.c")
else()
  set(FIGOS_BOARD_SRCS "core/board.c" "core/qspi_io.c")
endif()
# What only the ESP32-S3 boards' builds have: their panels, their LEDs, the scan-out's benchmark and the WebAssembly
# runtime for installed apps (its code and an app's memory don't fit beside the drawing in the C6's 512 KB).
if(figos_board STREQUAL "waveshare-c6-amoled-2.16")
  set(FIGOS_CHIP_SRCS "sys/wasm_none.c")
  set(FIGOS_CHIP_REQUIRES esp_driver_i2s esp_driver_sdspi sdmmc fatfs ieee802154 esp_coex)
else()
  set(FIGOS_CHIP_SRCS "core/perf.c" "sys/wasm_apps.c")
  set(FIGOS_CHIP_REQUIRES espressif__esp_lcd_co5300 waveshare__esp32_s3_touch_amoled_1_75c espressif__esp_lcd_gc9a01
                          espressif__led_strip esp_driver_pcnt esp_driver_rmt esp_driver_ledc wamr)
endif()
idf_component_register(SRCS ${FIGOS_BOARD_SRCS} ${FIGOS_CHIP_SRCS} "core/gfx.c" "core/gfx_bands.c" "core/glyphs.c" "core/shapes.c" "core/shapes_ref.c" "core/text.c" "core/text_fonts.c"
                            "core/theme.c" "core/audio.c" "core/settings.c" "core/net.c" "core/imu.c" "core/http.c" "core/place.c" "core/console.c" "core/heapwho.c" "core/pm.c" "core/hwinfo.c"
                            "ui/spring.c" "ui/curved_text.c" "ui/scaling_list.c" "ui/icons.c" "ui/list.c" "ui/widgets.c" "ui/glass.c" "ui/pill.c" "ui/circ.c" "ui/carousel.c" "ui/dot_dial.c" "ui/wheels.c" "ui/mode_dial.c" "ui/thermo.c" "ui/ring.c" "ui/slices.c" "ui/pad.c" "ui/dialog.c" "ui/sheet.c" "ui/talkbar.c" "ui/text_edit.c" "ui/textview.c" "ui/link_status.c" "ui/loading.c"
                            "sys/nav.c" "sys/rotary.c" "sys/leds.c" "sys/os.c" "sys/home.c" "sys/qs.c" "sys/settings_app.c" "sys/clock.c" "sys/datetime_ui.c" "sys/notify.c" "sys/power.c" "sys/launcher.c" "sys/tour.c" "sys/face.c" "ui/menu.c" "ui/top_bar.c" "ui/app_icon.c" "sys/settings_icon.c"
                            "core/secret.c" "sys/link_ui.c" "link/link.c" "link/link_net.c" "link/lk_proto.c" "link/noise.c" "link/lk_crypto.c" "link/lk_mdns.c" "link/lk_store.c" "link/lk_queue.c" "link/lk_flash.c" "sys/perm.c" "sys/recovery.c" "sys/recovery_ui.c" "sys/store_api.c" "sys/fig_err.c" "core/part.c" "core/recstore.c" "core/store.c" "core/logring.c" "core/cdinfo.c" "core/files.c" "core/radio.c" "core/things.c"
                            "third_party/monocypher/monocypher.c"
                            "core/net_saved.c" "core/improv.c" "core/portal.c" "core/portal_http.c" "sys/wifi_ui.c" "third_party/qrcodegen/qrcodegen.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "core" "ui" "sys" "link" "third_party/monocypher" "."
                       REQUIRES esp_lcd esp_driver_gpio esp_driver_i2c esp_driver_usb_serial_jtag nvs_flash esp_timer esp_wifi
                                esp_netif esp_event espressif__esp_codec_dev esp_driver_spi mbedtls esp_mm esp_hw_support esp_pm esp_http_client espressif__cjson esp_partition spi_flash espcoredump esp_app_format ${FIGOS_CHIP_REQUIRES}
                       EMBED_FILES ${FIGOS_FONT_FILES} "assets/test/dictation.pcm")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-function -Wno-unused-variable)
if(figos_board STREQUAL "waveshare-c6-amoled-2.16")
  # no PSRAM and one core: the names the code asks for both by, mapped once for the OS and every app (core/nopsram.h)
  # (its GCC warns of every strncpy meant to cut a long name)
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-stringop-truncation)
  target_compile_options(${COMPONENT_LIB} PUBLIC "$<$<COMPILE_LANGUAGE:C>:SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/core/nopsram.h>")
endif()
# FIGOS_HEAPWHO=1 in the environment when CMake runs: the console's `heapwho` lists who holds the memory (core/heapwho.c)
if("$ENV{FIGOS_HEAPWHO}" STREQUAL "1")
  set_source_files_properties("core/heapwho.c" PROPERTIES COMPILE_DEFINITIONS FIGOS_HEAPWHO=1)
  foreach(f malloc calloc realloc free heap_caps_malloc heap_caps_calloc heap_caps_realloc heap_caps_free pvPortMalloc vPortFree)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${f}")
  endforeach()
endif()

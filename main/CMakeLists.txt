idf_build_get_property(figos_board FIGOS_BOARD)
set(apps timer pomodoro tiles level weather tiltmaze controller notes playground lamp orbit)
if(figos_board STREQUAL "waveshare-c6-amoled-2.16")
  list(REMOVE_ITEM apps lamp)                      # (it needs the CrowPanel's LEDs)
  list(APPEND apps home files)                     # (they need its 802.15.4 radio, its card slot)
endif()
idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES figos ${apps})

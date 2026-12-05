if(CONFIG_ZMK_KSCAN_JOYSTICK)
  zephyr_library()
  zephyr_library_sources(
    drivers/kscan/kscan_joystick.c
    drivers/kscan/joystick_logic.c
  )
endif()

if(CONFIG_JOYBALL42_STICK_PROBE)
  zephyr_library()
  zephyr_library_sources(drivers/stick_probe/stick_probe.c)
endif()

if(CONFIG_JOYBALL42_BALL_TUNE)
  zephyr_library_named(joyball42_ball_tune)
  zephyr_library_sources(
    drivers/ball_tune/ball_tune.c
    drivers/ball_tune/ball_tune_logic.c
  )
  zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)
endif()

if(CONFIG_JOYBALL42_ONE_HOST)
  zephyr_library_named(joyball42_one_host)
  zephyr_library_sources(
    drivers/one_host/one_host.c
    drivers/one_host/one_host_logic.c
  )
  zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)
  # ZMK has no getter for the output setting: catch the &out behavior's calls instead.
  zephyr_ld_options(
    -Wl,--wrap=zmk_endpoints_select_transport
    -Wl,--wrap=zmk_endpoints_toggle_transport
  )
endif()

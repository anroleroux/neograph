cmake_minimum_required(VERSION 3.13...3.27)

include(pico_sdk_import.cmake)

project(twitcher)

pico_sdk_init()

#/* Reserve 4KB at the end of flash for settings */
# __flash_settings_start = ORIGIN(flash) + LENGTH(flash) - 0x1000;

add_executable(twitcher
    src/main.c
    src/wifi.c
    src/tcpserver.c
    src/websockets.c
    src/config.c
    src/config/config_iterator.c
    src/hwman.c
    src/program.c
    src/stepper.c
    src/servo.c
    src/neopixel.c
    src/ds18b20.c
    src/encoder.c
    src/ultrasonic.c
    src/light.c
    src/clock.c
    src/timesync.c
    src/keyboard.c
    src/mouse.c
    src/polyverse.c
    src/polyverse/pv_proto.c
    src/usb_descriptors.c
    src/networking/dhcpserver.c
    src/networking/ws_frame.c
)

# NeoPixels (src/neopixel.c) are driven by a PIO program.
pico_generate_pio_header(twitcher ${CMAKE_CURRENT_LIST_DIR}/src/ws2812.pio)

# polyverse (src/polyverse.c): the Supabase project its pv-device function runs in
# (empty: off), and which polyverse, 0 staging or 1 production. The Makefile sets them.
set(POLYVERSE_URL "" CACHE STRING "polyverse's Supabase project URL; empty turns polyverse off")
set(POLYVERSE_ENV 0 CACHE STRING "polyverse environment: 0 staging, 1 production")

# The firmware's version, as polyverse shows it: the commit it was built from.
execute_process(COMMAND git describe --tags --always --dirty
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE FIRMWARE_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (NOT FIRMWARE_VERSION)
    set(FIRMWARE_VERSION "dev")
endif()

target_compile_definitions(twitcher PRIVATE
    CYW43_COUNTRY_CODE=CYW43_COUNTRY_SOUTH_AFRICA
    POLYVERSE_URL="${POLYVERSE_URL}"
    POLYVERSE_ENV=${POLYVERSE_ENV}
    FIRMWARE_VERSION="${FIRMWARE_VERSION}"
    # altcp_tls accepts any certificate unless told otherwise.
    ALTCP_MBEDTLS_AUTHMODE=MBEDTLS_SSL_VERIFY_REQUIRED
)

target_include_directories(twitcher PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/src
)

target_link_libraries(twitcher
    pico_stdlib
    hardware_adc
    hardware_pwm
    hardware_pio
    hardware_dma
    pico_mbedtls
    pico_multicore
    pico_cyw43_arch_lwip_poll
    pico_lwip_sntp
    pico_lwip_mbedtls
    pico_lwip_mdns
    m
)

# Enable USB output, disable UART output.
pico_enable_stdio_usb(twitcher 1)
pico_enable_stdio_uart(twitcher 0)

# The USB port is also a keyboard (src/keyboard.c) and a mouse (src/mouse.c).
# pico_stdio_usb starts TinyUSB and runs its task, as long as the app doesn't link tinyusb_device itself (SDK 2.0 to
# 2.1 then leave both to the app), so TinyUSB comes in through pico_stdio_usb, with
# src/tusb_config.h, and only its descriptors are replaced by src/usb_descriptors.c:
# its descriptors file skips them when it sees LIB_TINYUSB_DEVICE.
set_source_files_properties(${PICO_SDK_PATH}/src/rp2_common/pico_stdio_usb/stdio_usb_descriptors.c
    PROPERTIES COMPILE_DEFINITIONS LIB_TINYUSB_DEVICE=1)

# lwIP's TLS layer ignores some return values.
set_source_files_properties(${PICO_LWIP_PATH}/src/apps/altcp_tls/altcp_tls_mbedtls.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-result")

pico_add_extra_outputs(twitcher)
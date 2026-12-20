cmake_minimum_required(VERSION 3.16)

option(IC9100_HOST_BUILD "Build host unit tests and simulator instead of RP2040 firmware" OFF)
set(IC9100_AUDIO_CODEC "GENERIC_I2S" CACHE STRING "Audio codec HAL backend (GENERIC_I2S or WM8960)")

if(NOT IC9100_HOST_BUILD)
    set(PICO_BOARD pico CACHE STRING "Pico board type")
    include(cmake/pico_sdk_import.cmake)
endif()

project(ic9100_net C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Hardware-independent core library (shared between RP2040 firmware and host tests/sim)
add_library(ic9100_core STATIC
    src/common/crc32.c
    src/config/app_config.c
    src/civ/civ_frame.c
    src/civ/civ_bus.c
    src/civ/ic9100_civ.c
    src/icom_lan/icom_lan_proto.c
    src/icom_lan/icom_lan_server.c
    src/audio/half_duplex_audio.c
    src/cli/usb_cli.c
)

target_include_directories(ic9100_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_options(ic9100_core PRIVATE
    -Wall -Wextra
    $<$<BOOL:${IC9100_HOST_BUILD}>:-Wpedantic>
    $<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration>
)

if(IC9100_HOST_BUILD)
    target_compile_definitions(ic9100_core PUBLIC IC9100_HOST_BUILD=1)

    enable_testing()

    add_executable(test_common
        tests/unit/test_common.c
    )
    target_link_libraries(test_common PRIVATE ic9100_core)
    target_include_directories(test_common PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit)
    target_compile_options(test_common PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME test_common COMMAND test_common)

    add_executable(test_civ
        tests/unit/test_civ.c
        tests/sim/mock_ic9100.c
    )
    target_link_libraries(test_civ PRIVATE ic9100_core)
    target_include_directories(test_civ PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/sim
    )
    target_compile_options(test_civ PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME test_civ COMMAND test_civ)

    add_executable(test_icom_lan
        tests/unit/test_icom_lan.c
        tests/sim/mock_ic9100.c
    )
    target_link_libraries(test_icom_lan PRIVATE ic9100_core)
    target_include_directories(test_icom_lan PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/sim
    )
    target_compile_options(test_icom_lan PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME test_icom_lan COMMAND test_icom_lan)

    add_executable(test_audio_watchdog
        tests/unit/test_audio_watchdog.c
    )
    target_link_libraries(test_audio_watchdog PRIVATE ic9100_core)
    target_include_directories(test_audio_watchdog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit)
    target_compile_options(test_audio_watchdog PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME test_audio_watchdog COMMAND test_audio_watchdog)

    # Native localhost UDP simulator (point wfview at 127.0.0.1 to test live)
    add_executable(ic9100_udp_sim
        tests/sim/ic9100_udp_sim.c
        tests/sim/mock_ic9100.c
    )
    target_link_libraries(ic9100_udp_sim PRIVATE ic9100_core m)
    target_include_directories(ic9100_udp_sim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/sim)
    target_compile_options(ic9100_udp_sim PRIVATE -Wall -Wextra -Wpedantic)

else()
    pico_sdk_init()

    target_link_libraries(ic9100_core PUBLIC
        pico_stdlib
        hardware_flash
        hardware_sync
        pico_unique_id
    )

    # WIZnet W5500 ioLibrary_Driver
    set(IOLIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ioLibrary_Driver)
    add_library(wiznet_iolib STATIC
        ${IOLIB_DIR}/Ethernet/wizchip_conf.c
        ${IOLIB_DIR}/Ethernet/socket.c
        ${IOLIB_DIR}/Ethernet/W5500/w5500.c
        ${IOLIB_DIR}/Internet/DHCP/dhcp.c
    )
    target_include_directories(wiznet_iolib PUBLIC
        ${IOLIB_DIR}/Ethernet
        ${IOLIB_DIR}/Ethernet/W5500
        ${IOLIB_DIR}/Internet/DHCP
    )
    target_compile_definitions(wiznet_iolib PUBLIC
        _WIZCHIP_=5500
    )
    target_link_libraries(wiznet_iolib PUBLIC pico_stdlib)

    add_executable(ic9100_net
        src/main.c
        src/net/w5500_port.c
        src/civ/civ_uart_rp2040.c
        src/audio/audio_codec_hal.c
        src/audio/i2s_rp2040.c
    )

    pico_generate_pio_header(ic9100_net
        ${CMAKE_CURRENT_SOURCE_DIR}/src/audio/i2s_rp2040.pio
    )

    target_compile_definitions(ic9100_net PRIVATE
        IC9100_CODEC_${IC9100_AUDIO_CODEC}=1
    )

    target_compile_options(ic9100_net PRIVATE
        -Wall -Wextra
        $<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration>
    )

    target_link_libraries(ic9100_net PRIVATE
        ic9100_core
        wiznet_iolib
        pico_stdlib
        pico_multicore
        hardware_spi
        hardware_dma
        hardware_uart
        hardware_pio
        hardware_i2c
        hardware_pwm
        hardware_flash
        hardware_sync
        hardware_watchdog
        pico_unique_id
    )

    # Use USB-CDC for diagnostics/config CLI; UART0 is dedicated to IC-9100 CI-V
    pico_enable_stdio_usb(ic9100_net 1)
    pico_enable_stdio_uart(ic9100_net 0)

    pico_add_extra_outputs(ic9100_net)
endif()

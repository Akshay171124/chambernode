cmake_minimum_required(VERSION 3.13)

# Must come before project(): it finds the SDK (PICO_SDK_PATH) and selects the
# arm-none-eabi toolchain (PICO_TOOLCHAIN_PATH), both from the environment.
include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

# FreeRTOS-Kernel (submodule, tag V11.3.3), RP2040 port. Also before project().
# Only the FreeRTOS-Kernel target is linked: no FreeRTOS-Kernel-Heap* target,
# so no heap_N.c and no pvPortMalloc (static allocation only).
set(FREERTOS_KERNEL_PATH ${CMAKE_CURRENT_LIST_DIR}/../third_party/FreeRTOS-Kernel)
include(${FREERTOS_KERNEL_PATH}/portable/ThirdParty/GCC/RP2040/FreeRTOS_Kernel_import.cmake)

option(CHAMBERNODE_TRACE "Drive trace pins on FreeRTOS context switches" ON)

project(chambernode_fw C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

pico_sdk_init()

include(${CMAKE_CURRENT_LIST_DIR}/core.cmake)

set(CHAMBERNODE_RP2040_SOURCES
  ${CMAKE_CURRENT_LIST_DIR}/hal/rp2040/rp2040_clock.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hal/rp2040/rp2040_gpio.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hal/rp2040/rp2040_i2c.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hal/rp2040/rp2040_spi.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hal/rp2040/rp2040_uart.cpp
  ${CMAKE_CURRENT_LIST_DIR}/app/main.cpp
  ${CMAKE_CURRENT_LIST_DIR}/app/rtos/rtos_clock.cpp
  ${CMAKE_CURRENT_LIST_DIR}/app/rtos/trace.c
  ${CMAKE_CURRENT_LIST_DIR}/app/rtos/static_memory.c)

set(CHAMBERNODE_OWN_SOURCES
  ${CHAMBERNODE_FIRMWARE_SOURCES}
  ${CHAMBERNODE_APP_SOURCES}
  ${CHAMBERNODE_RP2040_SOURCES})

add_executable(chambernode_fw ${CHAMBERNODE_OWN_SOURCES})
target_include_directories(chambernode_fw PRIVATE
  ${CHAMBERNODE_FIRMWARE_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/app/rtos)

if(CHAMBERNODE_TRACE)
  target_compile_definitions(chambernode_fw PRIVATE CHAMBERNODE_TRACE=1)
else()
  target_compile_definitions(chambernode_fw PRIVATE CHAMBERNODE_TRACE=0)
endif()

# The SDK's libraries are INTERFACE libraries: their .c files are compiled as
# part of chambernode_fw itself. Target-wide warning flags would therefore
# also hit SDK code, so -Werror is attached to the project's own source files
# only. -fno-exceptions/-fno-rtti are the SDK defaults for C++; they are
# repeated here (-fno-rtti for C++ only) so the project's rule does not depend on an SDK default.
set_source_files_properties(${CHAMBERNODE_OWN_SOURCES} PROPERTIES
  COMPILE_OPTIONS "-Wall;-Wextra;-Werror;-fno-exceptions;$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>")

# No heap. Without this the SDK's new_delete.cpp (compiled into this target)
# supplies operator new/delete on top of malloc/free, and the compiler's
# deleting destructors (the HAL interfaces have virtual destructors) pull
# free() and the allocator's state into the image. main.cpp defines a trapping
# operator delete instead.
target_compile_definitions(chambernode_fw PRIVATE PICO_CXX_DISABLE_ALLOCATION_OVERRIDES=1)

target_link_libraries(chambernode_fw PRIVATE
  pico_stdlib
  hardware_i2c
  hardware_spi
  hardware_uart
  FreeRTOS-Kernel)

# UART0 carries only binary frames; USB is not used.
pico_enable_stdio_uart(chambernode_fw 0)
pico_enable_stdio_usb(chambernode_fw 0)

# .elf is the link output; this adds .uf2 (via picotool), .bin, .hex, .dis and .map.
pico_add_extra_outputs(chambernode_fw)

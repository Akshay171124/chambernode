# Portable firmware sources: they never include a Pico SDK header, so they
# compile both for the host (tests/CMakeLists.txt, against the fakes) and for
# the RP2040 (firmware/CMakeLists.txt). This file is the only place they are
# listed, so the image and the tests always build the same code.
set(CHAMBERNODE_FIRMWARE_DIR ${CMAKE_CURRENT_LIST_DIR})

set(CHAMBERNODE_FIRMWARE_SOURCES
  ${CHAMBERNODE_FIRMWARE_DIR}/hal/i2c_recovery.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/protocol/crc16.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/protocol/cobs.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/drivers/bme280_compensation.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/drivers/bme280.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/protocol/frame.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/protocol/frame_parser.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/protocol/dispatcher.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/protocol/log_frame.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/drivers/w25q_flash.cpp)

# Portable application code: device services and boot log texts.
set(CHAMBERNODE_APP_SOURCES
  ${CHAMBERNODE_FIRMWARE_DIR}/app/phase1_services.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/app/boot_log.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/app/sensor_core.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/app/storage_core.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/app/comms_services.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/app/comms_core.cpp
  ${CHAMBERNODE_FIRMWARE_DIR}/app/control_core.cpp)

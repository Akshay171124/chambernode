cmake_minimum_required(VERSION 3.20)
project(chambernode_tests C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(CHAMBERNODE_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz)
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest nlohmann_json)

enable_testing()
include(GoogleTest)

file(GLOB CHAMBERNODE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp)
set(CHAMBERNODE_FIRMWARE_SOURCES
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/hal/i2c_recovery.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/protocol/crc16.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/protocol/cobs.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/drivers/bme280_compensation.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/drivers/bme280.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/protocol/frame.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/protocol/frame_parser.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/protocol/dispatcher.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/protocol/log_frame.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/drivers/w25q_flash.cpp)
add_executable(chambernode_tests ${CHAMBERNODE_TEST_SOURCES} ${CHAMBERNODE_FIRMWARE_SOURCES})
target_include_directories(chambernode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
target_sources(chambernode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../sim/chips/bme280/bme280_model.c)
target_sources(chambernode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../sim/chips/w25q/w25q_model.c)
target_include_directories(chambernode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../sim/chips)
target_compile_definitions(chambernode_tests PRIVATE
  CHAMBERNODE_VECTORS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors")
target_compile_options(chambernode_tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(chambernode_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)

if(CHAMBERNODE_SANITIZE)
  target_compile_options(chambernode_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(chambernode_tests PRIVATE -fsanitize=address,undefined)
endif()

gtest_discover_tests(chambernode_tests)

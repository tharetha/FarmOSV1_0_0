cmake_minimum_required(VERSION 3.10)

project(FarmOSV1_0_0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Collect all source files automatically from specific directories
file(GLOB SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/core/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/managers/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/engine/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/devices/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ml/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/comms/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/simulation/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/utils/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp"
)

add_executable(FarmOSV1_0_0 ${SOURCES})

# Include all headers automatically
target_include_directories(FarmOSV1_0_0 PRIVATE
    core
    managers
    engine
    devices
    ml
    comms
    simulation
    utils
)

find_package(Threads REQUIRED)
target_link_libraries(FarmOSV1_0_0 PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(FarmOSV1_0_0 PRIVATE ws2_32 crypt32)
endif()

option(ENABLE_MQTT "Enable Paho MQTT" OFF)
if(ENABLE_MQTT)
    find_package(eclipse-paho-mqtt-c REQUIRED)
    find_package(PahoMqttCpp REQUIRED)
    target_link_libraries(FarmOSV1_0_0 PRIVATE PahoMqttCpp::paho-mqttpp3-static eclipse-paho-mqtt-c::paho-mqtt3a-static eclipse-paho-mqtt-c::paho-mqtt3c-static)
    target_compile_definitions(FarmOSV1_0_0 PRIVATE ENABLE_MQTT)
endif()

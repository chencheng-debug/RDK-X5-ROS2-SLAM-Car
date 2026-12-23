cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME ros2_radar)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/chassis/chassis.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/chassis/motor.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/control/heading.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/imu/imu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/BlueTooth/bt_frame.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/BlueTooth/bt_json.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/BlueTooth/bt_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/odom/odom_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/telemetry/telemetry.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/uart_tx/uart_tx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/uart_rx/uart_rx.c
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/chassis
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/BlueTooth
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/control
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/imu
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/odom
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/telemetry
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/uart_tx
    ${CMAKE_CURRENT_SOURCE_DIR}/USER/APP/uart_rx
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)

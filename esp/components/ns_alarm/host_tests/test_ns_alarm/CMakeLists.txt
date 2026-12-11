cmake_minimum_required(VERSION 3.16)

# This is a dedicated host test application, so always enable the gtest
# component, regardless of any cached ENABLE_TESTS value.
set(ENABLE_TESTS ON CACHE BOOL "Enable GoogleTest unit tests" FORCE)

# Make the ns_alarm component and the shared gtest component discoverable.
list(APPEND EXTRA_COMPONENT_DIRS
    "../../.." # esp/components
)

# Explicitly list the components to be included in the build.
set(COMPONENTS main ns_alarm)

# Standard ESP-IDF project configuration.
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(test_ns_alarm)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

cmake_minimum_required(VERSION 3.16)

# Point to your project's components/ directory
set(EXTRA_COMPONENT_DIRS "../components")

# Tell ESP-IDF to compile the test/ subfolder of alarm_manager
set(TEST_COMPONENTS "alarm_manager")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(cuttle_os_test_app)

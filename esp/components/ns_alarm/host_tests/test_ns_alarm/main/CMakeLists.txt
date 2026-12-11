idf_component_register(
    SRCS "main.cpp" "test_ns_alarm.cpp" "fake_esp_timer.cpp"
    INCLUDE_DIRS "."
    REQUIRES gtest ns_alarm
    WHOLE_ARCHIVE
)

# ns_alarm calls esp_restart(), which exits the process on the Linux target.
# Wrap it so tests can assert that a restart was requested.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_restart")

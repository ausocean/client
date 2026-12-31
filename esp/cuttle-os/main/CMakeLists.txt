idf_component_register(
  SRCS
    "cuttle-os.cpp"
    "src/netsender_helpers.cpp"
    "src/events.cpp"
  INCLUDE_DIRS
    "include"
  REQUIRES
    nvs_flash
    controller_board
)

target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++23)

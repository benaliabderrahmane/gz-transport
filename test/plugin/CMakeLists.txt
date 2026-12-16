# The transport plugin of the tests: GZ_TRANSPORT_IMPLEMENTATION=loopback
add_library(gz-transport-loopback SHARED LoopbackTransport.cc)
target_link_libraries(gz-transport-loopback
  PRIVATE
    ${PROJECT_LIBRARY_TARGET_NAME}
    gz-plugin::register
    CPPZMQ::CPPZMQ
    ${ZeroMQ_TARGET}
)

# How plugins are loaded.
gz_build_tests(TYPE INTEGRATION SOURCES transportPlugin.cc
  TEST_LIST test_list
  LIB_DEPS ${EXTRA_TEST_LIB_DEPS} test_config)
set_tests_properties(${test_list} PROPERTIES
  ENVIRONMENT_MODIFICATION "${PLUGIN_TEST_LIBRARY_PATH}")

set(TEST_TYPE "INTEGRATION")

set(tests
  authPubSub.cc
  scopedTopic.cc
  callback_scope_TEST.cc
  defunctSockets.cc
  statistics.cc
  twoProcsPubSub.cc
  twoProcsPubSubStats.cc
  twoProcsSrvCall.cc
  twoProcsSrvCallLateResponder.cc
  twoProcsSrvCallStress.cc
  twoProcsSrvCallSync1.cc
  twoProcsSrvCallWithoutInput.cc
  twoProcsSrvCallWithoutInputStress.cc
  twoProcsSrvCallWithoutInputSync1.cc
  twoProcsSrvCallWithoutOutput.cc
  twoProcsSrvCallWithoutOutputStress.cc
)

if (HAVE_ZENOH)
  list(APPEND tests
    zenohPublisherLeak.cc
    zenohShutdownStress.cc
    zenohTeardownFromCallback.cc)
endif()

# Transport plugins are loaded with dlopen().
if (UNIX)
  list(APPEND tests transportPlugin.cc)
endif()

# Test symbols having the right name on linux only.
if (UNIX AND NOT APPLE)
  configure_file(all_symbols_have_version.bash.in
    ${CMAKE_CURRENT_BINARY_DIR}/all_symbols_have_version.bash @ONLY)
  add_test(NAME INTEGRATION_versioned_symbols
    COMMAND bash ${CMAKE_CURRENT_BINARY_DIR}/all_symbols_have_version.bash $<TARGET_FILE:${PROJECT_LIBRARY_TARGET_NAME}>)
endif()

gz_build_tests(TYPE INTEGRATION SOURCES ${tests}
  TEST_LIST test_list
  LIB_DEPS ${EXTRA_TEST_LIB_DEPS} test_config)

foreach(test ${test_list})
  set(_env_vars)
  list(APPEND _env_vars "GZ_IP=127.0.0.1")
  set_property(TEST ${test} PROPERTY ENVIRONMENT "${_env_vars}")
  # Two-process tests use multicast discovery which can fail when too many
  # tests run simultaneously. Use a resource lock to limit concurrency.
  set_property(TEST ${test} PROPERTY RESOURCE_LOCK "multicast_discovery")
endforeach()

set(auxiliary_files
  authPubSubSubscriberInvalid_aux
  fastPub_aux
  fastPubLoop_aux
  pub_aux
  pub_aux_throttled
  scopedTopicSubscriber_aux
  subscriberOnly_aux
  twoProcsPublisher_aux
  twoProcsPubSubMixedSubscribers_aux
  twoProcsPubSubSingleSubscriber_aux
  twoProcsPubSubSubscriber_aux
  twoProcsSrvCallReplier_aux
  twoProcsSrvCallReplierInc_aux
  twoProcsSrvCallWithoutInputReplier_aux
  twoProcsSrvCallWithoutInputReplierInc_aux
  twoProcsSrvCallWithoutOutputReplier_aux
  twoProcsSrvCallWithoutOutputReplierInc_aux
)

if (HAVE_ZENOH)
  list(APPEND auxiliary_files
    zenohPublisherLeak_aux
    zenohShutdown_aux
    zenohTeardownFromCallback_aux)
endif()

# Build the auxiliary files.
foreach(AUX_EXECUTABLE ${auxiliary_files})
  gz_add_executable(${AUX_EXECUTABLE} test_executables/${AUX_EXECUTABLE}.cc)

  # Link the libraries that we always need.
  target_link_libraries(${AUX_EXECUTABLE}
    PRIVATE
      ${PROJECT_LIBRARY_TARGET_NAME}
      gtest
      ${EXTRA_TEST_LIB_DEPS}
      test_config
  )

  if (HAVE_ZENOH)
    target_link_libraries(${AUX_EXECUTABLE}
      PRIVATE
        zenohcxx::zenohc
    )
  endif()
endforeach(AUX_EXECUTABLE)

# Plugins for transportPlugin.cc: a working one and two that must be refused.
if (TARGET INTEGRATION_transportPlugin)
  foreach(plugin fake badversion)
    add_library(gz-transport-${plugin} SHARED fakeTransportPlugin.cc)
    target_link_libraries(gz-transport-${plugin}
      PRIVATE ${PROJECT_LIBRARY_TARGET_NAME})
  endforeach()
  target_compile_definitions(gz-transport-fake
    PRIVATE FAKE_ABI_VERSION=GZ_TRANSPORT_PLUGIN_ABI_VERSION)
  target_compile_definitions(gz-transport-badversion
    PRIVATE FAKE_ABI_VERSION=0)
  file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/noentry.cc
    CONTENT "int noentry;\n")
  add_library(gz-transport-noentry SHARED
    ${CMAKE_CURRENT_BINARY_DIR}/noentry.cc)
  add_dependencies(INTEGRATION_transportPlugin
    gz-transport-fake gz-transport-badversion gz-transport-noentry)
  target_link_libraries(INTEGRATION_transportPlugin
    ${PROJECT_LIBRARY_TARGET_NAME}-log ${CMAKE_DL_LIBS})
  set_property(TEST INTEGRATION_transportPlugin APPEND PROPERTY ENVIRONMENT
    "LD_LIBRARY_PATH=$<TARGET_FILE_DIR:gz-transport-fake>:$ENV{LD_LIBRARY_PATH}"
    "DYLD_LIBRARY_PATH=$<TARGET_FILE_DIR:gz-transport-fake>")
endif()

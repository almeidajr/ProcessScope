find_package(GTest CONFIG REQUIRED)
add_executable(ProcessScopeTests snapshot_test.cpp native_test.cpp monitoring_test.cpp monitoring_notice_test.cpp
    process_changes_test.cpp cpu_usage_test.cpp monitor_command_test.cpp arguments_test.cpp sleep_resume_test.cpp
    formatting_test.cpp diagnostics_test.cpp collection_test.cpp
    monitoring_worker_test.cpp)
target_link_libraries(ProcessScopeTests PRIVATE snapshot GTest::gtest_main)
include(GoogleTest)
gtest_discover_tests(ProcessScopeTests DISCOVERY_TIMEOUT 30)

add_test(NAME collection.no_per_process_opens
    COMMAND "${CMAKE_LINKER}" /dump /imports $<TARGET_FILE:ProcessScope>)
set_tests_properties(collection.no_per_process_opens PROPERTIES
    FAIL_REGULAR_EXPRESSION "OpenProcess[^A-Za-z]")

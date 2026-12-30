find_package(GTest CONFIG REQUIRED)
add_executable(ProcessScopeTests snapshot_test.cpp native_test.cpp monitoring_test.cpp monitoring_notice_test.cpp
    process_changes_test.cpp cpu_usage_test.cpp monitor_command_test.cpp arguments_test.cpp sleep_resume_test.cpp
    formatting_test.cpp diagnostics_test.cpp collection_test.cpp
    monitoring_view_test.cpp monitoring_worker_test.cpp manifest_test.cpp window_style_test.cpp main_window_test.cpp ../src/ProcessScope.manifest)
target_link_libraries(ProcessScopeTests PRIVATE snapshot GTest::gtest_main)
target_compile_definitions(ProcessScopeTests PRIVATE GUI_PROGRAM=L"$<TARGET_FILE:ProcessScopeGui>")
add_dependencies(ProcessScopeTests ProcessScopeGui)
include(GoogleTest)
gtest_discover_tests(ProcessScopeTests DISCOVERY_TIMEOUT 30 PROPERTIES TIMEOUT 60)

foreach(program IN ITEMS ProcessScope ProcessScopeGui)
    add_test(NAME collection.no_per_process_opens.${program}
        COMMAND "${CMAKE_LINKER}" /dump /imports $<TARGET_FILE:${program}>)
    set_tests_properties(collection.no_per_process_opens.${program} PROPERTIES
        FAIL_REGULAR_EXPRESSION "OpenProcess[^A-Za-z]")
endforeach()

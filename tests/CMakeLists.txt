find_package(GTest CONFIG REQUIRED)
add_executable(ProcessScopeTests native_test.cpp monitoring_test.cpp cpu_usage_test.cpp sleep_resume_test.cpp
    formatting_test.cpp diagnostics_test.cpp collection_test.cpp
    monitoring_view_test.cpp monitoring_worker_test.cpp manifest_test.cpp window_style_test.cpp main_window_test.cpp
    main_window_colors_test.cpp
    main_window_focus_test.cpp
    main_window_layout_test.cpp
    main_window_menu_test.cpp
    main_window_message_test.cpp
    main_window_table_test.cpp
    main_window_test_support.cpp
    monitoring_view_filter_test.cpp
    monitoring_view_message_test.cpp
    monitoring_view_order_test.cpp
    monitoring_view_test_support.cpp
    ../src/ProcessScope.manifest)
target_link_libraries(ProcessScopeTests PRIVATE snapshot GTest::gtest_main)
target_compile_definitions(ProcessScopeTests PRIVATE GUI_PROGRAM=L"$<TARGET_FILE:ProcessScope>")
add_dependencies(ProcessScopeTests ProcessScope)
include(GoogleTest)
gtest_discover_tests(ProcessScopeTests DISCOVERY_TIMEOUT 30 PROPERTIES TIMEOUT 60)

add_test(NAME collection.no_per_process_opens
    COMMAND "${CMAKE_LINKER}" /dump /imports $<TARGET_FILE:ProcessScope>)
set_tests_properties(collection.no_per_process_opens PROPERTIES
    FAIL_REGULAR_EXPRESSION "OpenProcess[^A-Za-z]")

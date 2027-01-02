find_package(GTest CONFIG REQUIRED)
add_executable(ProcessScopeTests native_test.cpp monitoring_test.cpp cpu_usage_test.cpp sleep_resume_test.cpp
    formatting_test.cpp diagnostics_test.cpp collection_test.cpp
    monitoring_view_filter_test.cpp monitoring_view_held_order_test.cpp monitoring_view_message_test.cpp
    monitoring_view_rows_test.cpp monitoring_view_selection_test.cpp monitoring_view_session_test.cpp
    monitoring_view_sorting_test.cpp monitoring_view_status_line_test.cpp monitoring_view_test_support.cpp
    monitoring_worker_test.cpp manifest_test.cpp window_style_test.cpp
    main_window_accessibility_test.cpp main_window_colors_test.cpp main_window_command_bar_test.cpp
    main_window_filter_test.cpp main_window_layout_test.cpp main_window_lifetime_test.cpp
    main_window_messages_test.cpp main_window_table_menu_test.cpp main_window_table_test.cpp
    main_window_test_support.cpp gui_program_test.cpp prototype_look_test.cpp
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

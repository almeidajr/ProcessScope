cmake_minimum_required(VERSION 4.5)

project(
    ProcessScope
    VERSION 0.1.0
    LANGUAGES CXX
)

if(MSVC AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19.52.37029)
    message(FATAL_ERROR "ProcessScope requires MSVC 19.52.37029 or newer for /std:c++23.")
endif()

find_package(wil CONFIG REQUIRED)

add_library(snapshot STATIC
    src/formatting.cpp
    src/table.cpp
    src/command.cpp
    src/collection.cpp
    src/clock.cpp
    src/monitoring.cpp
    src/monitoring_worker.cpp
    src/monitoring_view.cpp
    src/diagnostics.cpp
    src/arguments.cpp
    src/ctrl_c.cpp
    src/window_style.cpp
    src/system_theme.cpp
    src/main_window.cpp
)
# The clang-tidy from Visual Studio lacks a header that the intrinsics behind C++/WinRT need.
set_source_files_properties(src/system_theme.cpp PROPERTIES COMPILE_DEFINITIONS _XM_NO_INTRINSICS_)
add_executable(ProcessScope src/main.cpp)
target_link_libraries(ProcessScope PRIVATE snapshot)
add_executable(ProcessScopeGui WIN32 src/gui_main.cpp src/ProcessScope.manifest)
target_link_libraries(ProcessScopeGui PRIVATE snapshot)
# QueryInterruptTime is not in kernel32.lib.
target_link_libraries(snapshot PRIVATE mincore comctl32 uxtheme dwmapi)
enable_testing()
add_subdirectory(tests)

foreach(target IN ITEMS ProcessScopeGui ProcessScopeTests)
    set(resource "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
    configure_file(src/ProcessScope.rc.in "${resource}" @ONLY)
    # Without this, a changed icon does not trigger a rebuild.
    set_source_files_properties("${resource}" TARGET_DIRECTORY ${target}
        PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ProcessScope.ico")
    target_sources(${target} PRIVATE "${resource}")
endforeach()

foreach(target IN ITEMS ProcessScope ProcessScopeGui ProcessScopeTests snapshot)
    target_compile_features(${target}
        PRIVATE cxx_std_23
    )
    set_property(TARGET ${target} PROPERTY CXX_SCAN_FOR_MODULES OFF)

    target_include_directories(${target}
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )

    target_link_libraries(${target}
        PRIVATE WIL::WIL
    )

    target_compile_definitions(${target}
        PRIVATE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            UNICODE
            _UNICODE
    )

    if(MSVC)
        set_property(TARGET ${target} PROPERTY COMPILE_WARNING_AS_ERROR ON)
        target_compile_options(${target}
            PRIVATE
                /W4
                /we4062
                /permissive-
                /utf-8
                /Zc:__cplusplus
        )
    endif()
endforeach()

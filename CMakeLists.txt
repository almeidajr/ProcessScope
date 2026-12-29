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
    src/table.cpp
    src/command.cpp
    src/collection.cpp
    src/clock.cpp
    src/monitoring.cpp
    src/diagnostics.cpp
    src/arguments.cpp
    src/ctrl_c.cpp
)
add_executable(ProcessScope src/main.cpp)
target_link_libraries(ProcessScope PRIVATE snapshot)
# QueryInterruptTime is not in kernel32.lib.
target_link_libraries(snapshot PRIVATE mincore)
enable_testing()
add_subdirectory(tests)

foreach(target IN ITEMS ProcessScope ProcessScopeTests snapshot)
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

# PROTOTYPE, throwaway: https://github.com/almeidajr/ProcessScope/issues/99
add_executable(LiveTablePrototype WIN32 prototype/live_table.cpp)
target_compile_features(LiveTablePrototype PRIVATE cxx_std_23)
target_compile_definitions(LiveTablePrototype PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_options(LiveTablePrototype PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
target_link_libraries(LiveTablePrototype PRIVATE snapshot WIL::WIL comctl32 oleacc ole32)

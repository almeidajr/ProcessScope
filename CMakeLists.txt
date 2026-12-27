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

add_executable(ProcessScope src/main.cpp)
target_compile_features(ProcessScope
    PRIVATE cxx_std_23
)
set_property(TARGET ProcessScope PROPERTY CXX_SCAN_FOR_MODULES OFF)

target_include_directories(ProcessScope
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(ProcessScope
    PRIVATE WIL::WIL
)

target_compile_definitions(ProcessScope
    PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE
)

if(MSVC)
    foreach(target IN ITEMS ProcessScope)
        set_property(TARGET ${target} PROPERTY COMPILE_WARNING_AS_ERROR ON)
        target_compile_options(${target}
            PRIVATE
                /W4
                /permissive-
                /utf-8
                /Zc:__cplusplus
        )
    endforeach()
endif()

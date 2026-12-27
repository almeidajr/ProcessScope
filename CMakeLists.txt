cmake_minimum_required(VERSION 3.25)

project(
    ProcessScope
    VERSION 0.1.0
    LANGUAGES CXX
)

find_package(wil CONFIG REQUIRED)

add_executable(ProcessScope src/main.cpp)
target_compile_features(ProcessScope
    PUBLIC cxx_std_20
)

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
        target_compile_options(${target}
            PRIVATE
                /W4
                /permissive-
                /utf-8
                /Zc:__cplusplus
        )
    endforeach()
endif()

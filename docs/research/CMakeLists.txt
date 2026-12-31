# Built with everything else, so that a changed interface cannot break them. Run them by hand, next to ProcessScope.exe.
foreach(program IN ITEMS accuracy overhead performance verify)
    add_executable(${program} ${program}.cpp)
    target_link_libraries(${program} PRIVATE snapshot)
    set_property(TARGET ${program} PROPERTY RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()

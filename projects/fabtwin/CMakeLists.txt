# FabTwin -- semiconductor equipment digital twin.
#
# fabtwin_core is a library so that the simulator binary, the test binaries,
# the benchmarks and (later) the integrated pipeline all drive exactly the same
# code. Nothing in the library writes to stdout or reads argv.

add_library(fabtwin_core STATIC
    src/models.cpp
    src/faults.cpp
    src/chamber.cpp
    src/robot.cpp
    src/tool.cpp
    src/fault_recovery_experiment.cpp
)

target_include_directories(fabtwin_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(fabtwin_core
    PUBLIC  fabsim_shared
    PRIVATE fabsim_warnings
)

# The simulator CLI.
add_executable(fabtwin_sim src/main.cpp)
target_link_libraries(fabtwin_sim PRIVATE fabtwin_core fabsim_warnings)

# Quantitative fault-containment / interlock validation -- see the file's own
# header comment for the methodology.
add_executable(fabtwin_fault_recovery_demo src/fault_recovery_demo.cpp)
target_link_libraries(fabtwin_fault_recovery_demo PRIVATE fabtwin_core fabsim_warnings)

# Config files are read at runtime by path; expose the directory so the tests
# and the binary can find the shipped examples without a relative-path walk.
target_compile_definitions(fabtwin_core PUBLIC
    FABTWIN_CONFIG_DIR="${CMAKE_CURRENT_SOURCE_DIR}/config"
)

if(FABSIM_BUILD_TESTS)
    foreach(t models controller chamber tool determinism fault_recovery)
        add_executable(test_fabtwin_${t} tests/test_${t}.cpp)
        target_link_libraries(test_fabtwin_${t} PRIVATE fabtwin_core fabsim_warnings)
        add_test(NAME fabtwin.${t} COMMAND test_fabtwin_${t})
    endforeach()
endif()

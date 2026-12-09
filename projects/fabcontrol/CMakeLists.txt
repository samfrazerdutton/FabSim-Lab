# FabControl -- equipment control system simulator.
#
# EDUCATIONAL SIMULATOR. Nothing here connects to real manufacturing equipment.
#
# The Rust crate under rust/ is NOT part of this build. It is an independent
# implementation of the same state machine used as a differential oracle, built
# with cargo and compared via tests/test_cross_language_transitions.py. See
# docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md for why it is not
# linked (the toolchains live in different operating systems on the reference
# machine).

add_library(fabcontrol_core STATIC
    src/state_machine.cpp
    src/interlocks.cpp
    src/controller.cpp
)

target_include_directories(fabcontrol_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

# fabtwin_core for the Chamber it drives; fabsim_shared comes through it.
target_link_libraries(fabcontrol_core
    PUBLIC  fabtwin_core
    PRIVATE fabsim_warnings
)

# The transition relation is written as switches with no default label, so
# -Wswitch promoted to an error is what makes the relation provably total:
# adding a state or trigger breaks the build until every interaction with it is
# handled. This is the C++ equivalent of Rust's exhaustive match, and it is
# promoted here regardless of the global FABSIM_WERROR setting because the
# guarantee depends on it.
if(NOT MSVC)
    target_compile_options(fabcontrol_core PRIVATE -Werror=switch)
endif()

# Emits the complete transition enumeration for the differential test.
add_executable(fabcontrol_dump_transitions src/dump_transitions.cpp)
target_link_libraries(fabcontrol_dump_transitions PRIVATE fabcontrol_core fabsim_warnings)

# Demonstration: drives a chamber through the controller, including refused
# commands, a fault, and an emergency stop.
add_executable(fabcontrol_demo src/main.cpp)
target_link_libraries(fabcontrol_demo PRIVATE fabcontrol_core fabsim_warnings)

if(FABSIM_BUILD_TESTS)
    foreach(t state_machine interlocks controller)
        add_executable(test_fabcontrol_${t} tests/test_${t}.cpp)
        target_link_libraries(test_fabcontrol_${t} PRIVATE fabcontrol_core fabsim_warnings)
        add_test(NAME fabcontrol.${t} COMMAND test_fabcontrol_${t})
    endforeach()
endif()

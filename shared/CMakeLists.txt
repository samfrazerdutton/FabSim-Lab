# shared/ -- the cross-project foundation: JSON, deterministic RNG, the event
# envelope and the event bus. Every project links this; nothing here depends on
# any project.

add_library(fabsim_shared STATIC
    src/json.cpp
    src/events.cpp
    src/event_bus.cpp
    src/config.cpp
    src/logging.cpp
    src/sha256.cpp
)

target_include_directories(fabsim_shared PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(fabsim_shared PRIVATE fabsim_warnings)

# The schema directory is located at runtime by the conformance tooling. Pass
# its path in rather than hardcoding a relative walk from the binary.
target_compile_definitions(fabsim_shared PUBLIC
    FABSIM_SCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/schemas"
)

find_package(Threads REQUIRED)
target_link_libraries(fabsim_shared PUBLIC Threads::Threads)

if(FABSIM_BUILD_TESTS)
    foreach(t json rng events event_bus config sha256)
        add_executable(test_shared_${t} tests/test_${t}.cpp)
        target_link_libraries(test_shared_${t} PRIVATE fabsim_shared fabsim_warnings)
        add_test(NAME shared.${t} COMMAND test_shared_${t})
    endforeach()
endif()

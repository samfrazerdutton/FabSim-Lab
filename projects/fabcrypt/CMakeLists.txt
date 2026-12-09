# FabCrypt -- cross-facility encrypted analytics via CKKS.
#
# Guards on FABSIM_HAVE_OPENFHE (set by the root CMakeLists.txt's
# find_package(OpenFHE)) and defines nothing at all if it is false, so the
# rest of the build stays green and CPU-only-everything-else keeps working
# on a machine without OpenFHE installed -- the same pattern CUDA and
# OpenMP use above it.
if(NOT FABSIM_HAVE_OPENFHE)
    return()
endif()

add_library(fabcrypt_core STATIC
    src/facility.cpp
    src/aggregator.cpp
    src/reference_backend.cpp
    src/openfhe_backend.cpp
)

target_include_directories(fabcrypt_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_include_directories(fabcrypt_core PRIVATE
    ${OpenFHE_INCLUDE}
    ${OpenFHE_INCLUDE}/core
    ${OpenFHE_INCLUDE}/pke
    ${OpenFHE_INCLUDE}/binfhe
)
target_link_directories(fabcrypt_core PUBLIC ${OpenFHE_LIBDIR})
target_link_libraries(fabcrypt_core
    PUBLIC  fabsim_shared ${OpenFHE_SHARED_LIBRARIES}
    PRIVATE fabsim_warnings
)
# So fabcrypt_demo and the test binaries find libOPENFHE*.so at runtime
# without the caller having to set LD_LIBRARY_PATH -- scripts/demo.sh and
# scripts/run_tests.sh promise "just run it", and that promise should not
# quietly need an extra environment variable only for this one project.
set_target_properties(fabcrypt_core PROPERTIES
    BUILD_RPATH "${OpenFHE_LIBDIR}"
    INSTALL_RPATH "${OpenFHE_LIBDIR}"
)

# OpenFHE's own flags (-Wno-parentheses among them) are not this project's
# -Werror policy; evaluator.hpp/aggregator.hpp/etc. are still built under
# fabsim_warnings, but the OpenFHE headers themselves are reached only
# through openfhe_backend.cpp, which needs to tolerate OpenFHE's own warning
# profile rather than failing this project's -Werror on someone else's code.
if(NOT MSVC)
    set_source_files_properties(src/openfhe_backend.cpp PROPERTIES
        COMPILE_OPTIONS "-Wno-old-style-cast;-Wno-sign-conversion;-Wno-conversion;-Wno-shadow;-Wno-unused-parameter;-Wno-unknown-pragmas;-Wno-pedantic;-Wno-overloaded-virtual;-Wno-non-virtual-dtor;-Wno-missing-field-initializers;-Wno-double-promotion"
    )
endif()

add_executable(fabcrypt_demo src/main.cpp)
target_link_libraries(fabcrypt_demo PRIVATE fabcrypt_core fabsim_warnings)
set_target_properties(fabcrypt_demo PROPERTIES BUILD_RPATH "${OpenFHE_LIBDIR}")

if(FABSIM_BUILD_TESTS)
    foreach(t backend facility aggregator threat_model)
        add_executable(test_fabcrypt_${t} tests/test_${t}.cpp)
        target_link_libraries(test_fabcrypt_${t} PRIVATE fabcrypt_core fabsim_warnings)
        set_target_properties(test_fabcrypt_${t} PROPERTIES BUILD_RPATH "${OpenFHE_LIBDIR}")
        add_test(NAME fabcrypt.${t} COMMAND test_fabcrypt_${t})
    endforeach()
endif()

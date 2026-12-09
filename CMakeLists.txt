cmake_minimum_required(VERSION 3.22)

project(FabSimLab
        VERSION 0.2.0
        DESCRIPTION "Semiconductor Manufacturing Simulation & Intelligence Laboratory"
        LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Build options
#
# The default configuration is CPU-only and builds with nothing but a C++20
# compiler and CMake. CUDA is opt-in and is detected rather than assumed, so
# the repository builds and its tests pass on a machine with no NVIDIA GPU.
# ---------------------------------------------------------------------------
option(FABSIM_ENABLE_CUDA   "Build the CUDA acceleration paths (requires nvcc)" OFF)
option(FABSIM_ENABLE_OPENMP "Use OpenMP for the multi-threaded CPU paths"       ON)
option(FABSIM_BUILD_TESTS   "Build the test binaries"                           ON)
option(FABSIM_BUILD_BENCH   "Build the benchmark binaries"                      ON)
option(FABSIM_WERROR        "Treat compiler warnings as errors"                 OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Export a compile database so clangd / clang-tidy see the real flags.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    # An unspecified build type means an unoptimized build, which would make
    # every CPU-versus-GPU number in docs/BENCHMARKS.md a lie. Default to
    # Release and say so.
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    message(STATUS "CMAKE_BUILD_TYPE was unset; defaulting to Release "
                   "(benchmarks are only meaningful in Release)")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ---------------------------------------------------------------------------
# Warning flags, applied through an interface target rather than globally so
# that third-party or generated sources can opt out.
# ---------------------------------------------------------------------------
add_library(fabsim_warnings INTERFACE)
if(MSVC)
    target_compile_options(fabsim_warnings INTERFACE /W4 /permissive-)
    if(FABSIM_WERROR)
        target_compile_options(fabsim_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(fabsim_warnings INTERFACE
        -Wall -Wextra -Wpedantic
        -Wshadow -Wconversion -Wsign-conversion
        -Wnon-virtual-dtor -Wold-style-cast -Wcast-align
        -Wunused -Woverloaded-virtual -Wdouble-promotion)
    if(FABSIM_WERROR)
        target_compile_options(fabsim_warnings INTERFACE -Werror)
    endif()
endif()

# ---------------------------------------------------------------------------
# Optional dependencies
# ---------------------------------------------------------------------------
if(FABSIM_ENABLE_OPENMP)
    find_package(OpenMP QUIET)
    if(OpenMP_CXX_FOUND)
        message(STATUS "OpenMP found: multi-threaded CPU paths enabled")
        set(FABSIM_HAVE_OPENMP TRUE)
    else()
        message(STATUS "OpenMP not found: CPU paths will run single-threaded")
        set(FABSIM_HAVE_OPENMP FALSE)
    endif()
else()
    set(FABSIM_HAVE_OPENMP FALSE)
endif()

set(FABSIM_HAVE_CUDA FALSE)
if(FABSIM_ENABLE_CUDA)
    include(CheckLanguage)
    check_language(CUDA)
    if(CMAKE_CUDA_COMPILER)
        enable_language(CUDA)
        set(CMAKE_CUDA_STANDARD 17)
        set(CMAKE_CUDA_STANDARD_REQUIRED ON)
        if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
            # 75 = Turing (RTX 2060), the development GPU for this project.
            # Override with -DCMAKE_CUDA_ARCHITECTURES=<sm> for other hardware.
            set(CMAKE_CUDA_ARCHITECTURES 75)
        endif()
        set(FABSIM_HAVE_CUDA TRUE)
        message(STATUS "CUDA enabled: ${CMAKE_CUDA_COMPILER_VERSION}, "
                       "architectures ${CMAKE_CUDA_ARCHITECTURES}")
    else()
        message(WARNING "FABSIM_ENABLE_CUDA=ON but no CUDA compiler was found. "
                        "Building CPU-only paths. Nothing will claim GPU results.")
    endif()
endif()

# OpenFHE (FabCrypt's CPU CKKS backend): detected, not assumed, exactly like
# CUDA and OpenMP above -- the build stays green and CPU-only-everything-
# else keeps working on a machine without it. FabCrypt's own CMakeLists.txt
# guards on FABSIM_HAVE_OPENFHE and defines nothing if it is false.
find_package(OpenFHE CONFIG QUIET)
if(OpenFHE_FOUND)
    set(FABSIM_HAVE_OPENFHE TRUE)
    message(STATUS "OpenFHE ${OpenFHE_VERSION} found: FabCrypt's CKKS backend enabled")
else()
    set(FABSIM_HAVE_OPENFHE FALSE)
    message(STATUS "OpenFHE not found: FabCrypt will not build. Nothing will claim "
                   "encrypted results.")
endif()

if(FABSIM_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(shared)

# Projects are added only once they have a build file. A project directory
# without a CMakeLists.txt is one whose C++ component is not implemented yet;
# the build stays green and the configuration summary below reports which
# components were actually compiled, rather than the build claiming more than
# exists. (FabPredict is Python-only and never appears here.)
set(FABSIM_CXX_PROJECTS "")
foreach(proj fabtwin wafervision fabcontrol integration fabcrypt)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/projects/${proj}/CMakeLists.txt)
        add_subdirectory(projects/${proj})
        list(APPEND FABSIM_CXX_PROJECTS ${proj})
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Configuration summary. Printed on every configure so a reviewer reading the
# build log knows exactly which paths were compiled.
# ---------------------------------------------------------------------------
message(STATUS "")
message(STATUS "FabSim-Lab ${PROJECT_VERSION} configuration")
message(STATUS "  build type .......... ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ compiler ........ ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  CUDA ................ ${FABSIM_HAVE_CUDA}")
message(STATUS "  OpenMP .............. ${FABSIM_HAVE_OPENMP}")
message(STATUS "  OpenFHE ............. ${FABSIM_HAVE_OPENFHE}")
message(STATUS "  tests ............... ${FABSIM_BUILD_TESTS}")
message(STATUS "  benchmarks .......... ${FABSIM_BUILD_BENCH}")
message(STATUS "  C++ projects ........ ${FABSIM_CXX_PROJECTS}")
message(STATUS "")

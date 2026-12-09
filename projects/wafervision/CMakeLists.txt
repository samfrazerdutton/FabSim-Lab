# WaferVision -- synthetic wafer image inspection pipeline.
#
# wafervision_core is CPU-only and has no dependency on fabtwin_core: it takes
# plain data (a zone-thickness vector, a within-spec flag), not a
# fabtwin::Wafer, so it is testable standalone. The demo binary links both,
# doing the fabtwin::Wafer -> plain-data adaptation itself, to actually
# exercise the integration seam ARCHITECTURE.md describes.

add_library(wafervision_core STATIC
    src/image.cpp
    src/generator.cpp
    src/pipeline.cpp
    src/inspector.cpp
)

target_include_directories(wafervision_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(wafervision_core
    PUBLIC  fabsim_shared
    PRIVATE fabsim_warnings
)

# The demonstration: runs a FabTwin lot through a real ClusterTool and
# inspects every wafer as it reaches inspection_queued, through the same
# InspectionHook seam FabControl's chamber integration uses for its own
# upstream. Needs fabtwin_core for fabtwin::ClusterTool and fabtwin::Wafer.
add_executable(wafervision_demo src/main.cpp)
target_link_libraries(wafervision_demo PRIVATE wafervision_core fabtwin_core fabsim_warnings)

if(FABSIM_BUILD_TESTS)
    foreach(t image generator pipeline inspector)
        add_executable(test_wafervision_${t} tests/test_${t}.cpp)
        target_link_libraries(test_wafervision_${t} PRIVATE wafervision_core fabsim_warnings)
        add_test(NAME wafervision.${t} COMMAND test_wafervision_${t})
    endforeach()
endif()

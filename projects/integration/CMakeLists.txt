# Phase 6: one process, one event bus, one run -- the unified pipeline across
# FabTwin, WaferVision and FabControl. No new library: this project is a
# single demonstration binary composing three already-tested cores, the same
# pattern wafervision_demo and fabcontrol_demo already use for their own
# narrower integrations.

add_executable(fabsim_unified_demo src/main.cpp)
target_link_libraries(fabsim_unified_demo PRIVATE
    fabtwin_core
    wafervision_core
    fabcontrol_core
    fabsim_warnings
)

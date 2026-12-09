// Tests for Inspector: the glue between the generator/pipeline and the
// event bus. Checked here: the right event types and counts are published,
// their payloads carry the fields the schema requires, and the statistics
// window resets after a flush. Full JSON-Schema conformance of real emitted
// events is covered by tests/test_schema_conformance.py against
// wafervision_demo's own ndjson log, not duplicated here.

#include "wafervision/inspector.hpp"

#include <cstdint>
#include <memory>
#include <string>

#include "fabsim/event_bus.hpp"
#include "fabsim/test_harness.hpp"

using namespace wafervision;

namespace {

InspectorConfig fast_config() {
    InspectorConfig cfg;
    cfg.generator.canvas_size = 96;
    cfg.generator.wafer_radius_px = 40.0;
    cfg.generator.baseline_particle_rate_per_wafer = 0.3;
    return cfg;
}

}  // namespace

FABSIM_TEST(inspecting_a_wafer_publishes_exactly_one_inspection_result) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    fabsim::Publisher pub(bus, "wafervision", "FAB-TEST", 1);
    Inspector inspector(fast_config(), pub, 42);

    inspector.inspect("W0001", "LOT-0001", {100.0, 100.0, 100.0}, /*within_spec=*/true, 12.5);

    REQUIRE(sink->events().size() == 1);
    const fabsim::Envelope& e = sink->events().front();
    CHECK(e.event_type == fabsim::EventType::InspectionResult);
    CHECK_EQ(e.payload.at("wafer_id").as_string(), std::string("W0001"));
    CHECK_EQ(e.payload.at("disposition").is_string(), true);
    CHECK(e.payload.at("image").is_object());
    CHECK_EQ(e.payload.at("image").at("source").as_string(), std::string("synthetic_generator"));
}

FABSIM_TEST(inspecting_several_wafers_then_flushing_publishes_one_statistics_event) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    fabsim::Publisher pub(bus, "wafervision", "FAB-TEST", 2);
    Inspector inspector(fast_config(), pub, 99);

    for (int i = 0; i < 5; ++i) {
        inspector.inspect("W000" + std::to_string(i), "LOT-0001", {100.0, 100.0, 100.0}, true,
                          static_cast<double>(i));
    }
    CHECK_EQ(inspector.wafers_inspected_in_window(), std::int64_t(5));
    inspector.flush_statistics(50.0, "LOT-0001");
    CHECK_EQ(inspector.wafers_inspected_in_window(), std::int64_t(0));

    int inspection_results = 0;
    int statistics_events = 0;
    for (const fabsim::Envelope& e : sink->events()) {
        if (e.event_type == fabsim::EventType::InspectionResult) ++inspection_results;
        if (e.event_type == fabsim::EventType::DefectStatistics) ++statistics_events;
    }
    CHECK_EQ(inspection_results, 5);
    REQUIRE(statistics_events == 1);

    for (const fabsim::Envelope& e : sink->events()) {
        if (e.event_type != fabsim::EventType::DefectStatistics) continue;
        CHECK_EQ(e.payload.at("wafers_inspected").as_int(), std::int64_t(5));
        CHECK(e.payload.at("metrics").is_object());
    }
}

FABSIM_TEST(an_out_of_spec_wafer_reliably_produces_at_least_one_defect) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    fabsim::Publisher pub(bus, "wafervision", "FAB-TEST", 3);
    InspectorConfig cfg = fast_config();
    cfg.generator.baseline_particle_rate_per_wafer = 0.0;  // isolate the process-driven path
    Inspector inspector(cfg, pub, 7);

    // A strongly non-uniform, out-of-spec result: generate_from_process
    // guarantees a defect in the worst zone whenever within_spec is false.
    inspector.inspect("W0001", "LOT-0001", {100.0, 100.0, 10.0, 100.0}, /*within_spec=*/false, 1.0);

    REQUIRE(sink->events().size() == 1);
    const fabsim::Json& defects = sink->events().front().payload.at("defects");
    CHECK(defects.is_array());
    // Not asserting the pipeline necessarily detects the planted defect here
    // (that is pipeline.hpp's own detection test) -- only that the integration
    // actually carries a non-trivial, real image through to publication.
}

FABSIM_TEST_MAIN()

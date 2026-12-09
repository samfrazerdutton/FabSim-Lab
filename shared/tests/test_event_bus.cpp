#include "fabsim/event_bus.hpp"
#include "fabsim/test_harness.hpp"

#include <atomic>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace fabsim;

namespace {

// Tests write into the build tree's working directory. Each test uses a
// distinct name so a parallel ctest run cannot collide.
std::string temp_path(const char* stem) {
    return std::string("fabsim_test_") + stem + ".ndjson";
}

Json telemetry_payload(double pressure) {
    TelemetryPayload p;
    p.module_type = ModuleType::PlasmaEtch;
    p.sensors.push_back({"chamber_pressure", pressure, "Pa", SensorQuality::Good});
    return p.to_json();
}

}  // namespace

FABSIM_TEST(publisher_stamps_sequence_and_ids) {
    EventBus bus;
    auto mem = std::make_shared<InMemorySink>();
    bus.add_sink(mem);
    Publisher pub(bus, "fabtwin", "FAB-A", 4242);

    for (int i = 0; i < 5; ++i) {
        pub.publish(EventType::EquipmentTelemetry, i * 0.5, "ETCH-01", telemetry_payload(0.6));
    }

    REQUIRE(mem->events().size() == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        const Envelope& e = mem->events()[i];
        CHECK_EQ(e.sequence, static_cast<std::int64_t>(i));
        CHECK_EQ(e.facility_id, std::string("FAB-A"));
        CHECK_EQ(e.equipment_id, std::string("ETCH-01"));
        CHECK_EQ(e.schema_version, std::string(kSchemaVersion));
        CHECK_EQ(e.event_id, derive_event_id(4242, "fabtwin", static_cast<std::int64_t>(i)));
        CHECK_NEAR(e.sim_time_s, static_cast<double>(i) * 0.5, 0.0);
    }
    CHECK_EQ(bus.published(), std::int64_t(5));
    CHECK_EQ(pub.sequence(), std::int64_t(5));
}

FABSIM_TEST(publisher_rejects_an_invalid_facility) {
    EventBus bus;
    CHECK_THROWS_AS(Publisher(bus, "fabtwin", "fab-a", 1), std::invalid_argument);
    CHECK_THROWS_AS(Publisher(bus, "", "FAB-A", 1), std::invalid_argument);
}

FABSIM_TEST(sequence_numbers_are_per_producer) {
    // A gap in one producer's sequence must mean a dropped event, which only
    // works if producers do not share a counter.
    EventBus bus;
    auto mem = std::make_shared<InMemorySink>();
    bus.add_sink(mem);
    Publisher twin(bus, "fabtwin", "FAB-A", 1);
    Publisher control(bus, "fabcontrol", "FAB-A", 1);

    twin.publish(EventType::EquipmentTelemetry, 0.0, "ETCH-01", telemetry_payload(0.6));
    control.publish(EventType::EquipmentTelemetry, 0.0, "ETCH-01", telemetry_payload(0.6));
    twin.publish(EventType::EquipmentTelemetry, 1.0, "ETCH-01", telemetry_payload(0.6));

    REQUIRE(mem->events().size() == 3);
    CHECK_EQ(mem->events()[0].sequence, std::int64_t(0));
    CHECK_EQ(mem->events()[1].sequence, std::int64_t(0));
    CHECK_EQ(mem->events()[2].sequence, std::int64_t(1));
    // Different producers with the same seed and sequence still get different
    // event ids, because the producer name is mixed in.
    CHECK_NE(mem->events()[0].event_id, mem->events()[1].event_id);
}

FABSIM_TEST(subscribers_receive_only_their_type) {
    EventBus bus;
    int telemetry_seen = 0;
    int wafer_seen = 0;
    int all_seen = 0;
    bus.subscribe(EventType::EquipmentTelemetry, [&](const Envelope&) { ++telemetry_seen; });
    bus.subscribe(EventType::WaferProcessEvent, [&](const Envelope&) { ++wafer_seen; });
    bus.subscribe_all([&](const Envelope&) { ++all_seen; });

    Publisher pub(bus, "fabtwin", "FAB-A", 1);
    pub.publish(EventType::EquipmentTelemetry, 0.0, "ETCH-01", telemetry_payload(0.6));

    WaferEventPayload w;
    w.wafer_id = "W0001";
    w.lot_id = "LOT-A";
    w.slot = 1;
    w.stage = WaferStage::Queued;
    pub.publish(EventType::WaferProcessEvent, 0.1, "ETCH-01", w.to_json());
    pub.publish(EventType::WaferProcessEvent, 0.2, "ETCH-01", w.to_json());

    CHECK_EQ(telemetry_seen, 1);
    CHECK_EQ(wafer_seen, 2);
    CHECK_EQ(all_seen, 3);
}

FABSIM_TEST(unsubscribe_stops_delivery) {
    EventBus bus;
    int seen = 0;
    const std::uint64_t id = bus.subscribe_all([&](const Envelope&) { ++seen; });
    Publisher pub(bus, "fabtwin", "FAB-A", 1);
    pub.publish(EventType::EquipmentTelemetry, 0.0, "ETCH-01", telemetry_payload(0.6));
    CHECK_EQ(seen, 1);
    CHECK(bus.unsubscribe(id));
    pub.publish(EventType::EquipmentTelemetry, 1.0, "ETCH-01", telemetry_payload(0.6));
    CHECK_EQ(seen, 1);
    CHECK(!bus.unsubscribe(id));  // already gone
    CHECK(!bus.unsubscribe(999));
}

FABSIM_TEST(a_throwing_subscriber_does_not_stop_the_simulation) {
    // One broken consumer must not take the run down, but the failure must be
    // visible rather than swallowed.
    EventBus bus;
    int good_seen = 0;
    bus.subscribe_all([](const Envelope&) { throw std::runtime_error("consumer bug"); });
    bus.subscribe_all([&](const Envelope&) { ++good_seen; });

    Publisher pub(bus, "fabtwin", "FAB-A", 1);
    pub.publish(EventType::EquipmentTelemetry, 0.0, "ETCH-01", telemetry_payload(0.6));

    CHECK_EQ(good_seen, 1);
    CHECK_EQ(bus.subscriber_errors(), std::int64_t(1));
    CHECK_EQ(bus.published(), std::int64_t(1));
}

FABSIM_TEST(null_sinks_and_callbacks_are_rejected) {
    EventBus bus;
    CHECK_THROWS_AS(bus.add_sink(nullptr), std::invalid_argument);
    CHECK_THROWS_AS(bus.subscribe(EventType::EquipmentTelemetry, SubscriberFn{}),
                    std::invalid_argument);
    CHECK_THROWS_AS(bus.subscribe_all(SubscriberFn{}), std::invalid_argument);
}

FABSIM_TEST(in_memory_sink_bounds_its_history) {
    InMemorySink sink(3);
    EventBus bus;
    // The sink is observed directly, so wrap it without taking ownership.
    auto shared = std::shared_ptr<InMemorySink>(&sink, [](InMemorySink*) {});
    bus.add_sink(shared);
    Publisher pub(bus, "fabtwin", "FAB-A", 1);
    for (int i = 0; i < 5; ++i) {
        pub.publish(EventType::EquipmentTelemetry, static_cast<double>(i), "ETCH-01",
                    telemetry_payload(0.6));
    }
    CHECK_EQ(sink.events().size(), std::size_t(3));
    CHECK_EQ(sink.dropped(), std::int64_t(2));
    // The retained window is the most recent three.
    CHECK_NEAR(sink.events().front().sim_time_s, 2.0, 0.0);
    CHECK_NEAR(sink.events().back().sim_time_s, 4.0, 0.0);
    sink.clear();
    CHECK_EQ(sink.events().size(), std::size_t(0));
    CHECK_EQ(sink.dropped(), std::int64_t(0));
}

FABSIM_TEST(ndjson_log_round_trips) {
    const std::string path = temp_path("roundtrip");
    {
        EventBus bus;
        bus.add_sink(std::make_shared<NdjsonFileSink>(path));
        Publisher pub(bus, "fabtwin", "FAB-A", 777);
        for (int i = 0; i < 10; ++i) {
            pub.publish(EventType::EquipmentTelemetry, static_cast<double>(i) * 0.25, "ETCH-01",
                        telemetry_payload(0.5 + 0.01 * i));
        }
        bus.flush();
    }

    const std::vector<Envelope> back = read_ndjson_log(path);
    REQUIRE(back.size() == 10);
    for (std::size_t i = 0; i < back.size(); ++i) {
        CHECK_EQ(back[i].sequence, static_cast<std::int64_t>(i));
        CHECK_NEAR(back[i].sim_time_s, static_cast<double>(i) * 0.25, 0.0);
        const double p =
            back[i].payload.at("sensors").at("chamber_pressure").at("value").as_double();
        CHECK_NEAR(p, 0.5 + 0.01 * static_cast<double>(i), 1e-15);
    }
    std::remove(path.c_str());
}

FABSIM_TEST(ndjson_log_is_one_object_per_line) {
    const std::string path = temp_path("lines");
    {
        EventBus bus;
        bus.add_sink(std::make_shared<NdjsonFileSink>(path));
        Publisher pub(bus, "fabtwin", "FAB-A", 1);
        for (int i = 0; i < 4; ++i) {
            pub.publish(EventType::EquipmentTelemetry, 0.0, "ETCH-01", telemetry_payload(0.6));
        }
        bus.flush();
    }
    std::FILE* f = std::fopen(path.c_str(), "rb");
    REQUIRE(f != nullptr);
    std::string content;
    char buf[4096];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        content.append(buf, n);
    std::fclose(f);
    int newlines = 0;
    for (char c : content) {
        if (c == '\n') ++newlines;
    }
    CHECK_EQ(newlines, 4);
    // No embedded newline inside a record.
    CHECK_EQ(content.back(), '\n');
    std::remove(path.c_str());
}

FABSIM_TEST(ndjson_reader_reports_the_failing_line_number) {
    const std::string path = temp_path("malformed");
    {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        REQUIRE(f != nullptr);
        std::fputs("{\"schema_version\":\"1.0.0\",\"event_type\":\"equipment.telemetry\",", f);
        std::fputs("\"event_id\":\"00000000000000000000000000000000\",", f);
        std::fputs("\"timestamp_utc\":\"2026-12-08T00:00:00.000000Z\",\"sim_time_s\":0,", f);
        std::fputs(
            "\"facility_id\":\"FAB-A\",\"sequence\":0,\"producer\":\"fabtwin\",\"payload\":{}}\n",
            f);
        std::fputs("\n", f);            // blank lines are skipped
        std::fputs("{not json}\n", f);  // line 3
        std::fclose(f);
    }
    NdjsonFileReader reader(path);
    Envelope e;
    CHECK(reader.next(e));  // the valid record
    bool reported_line_3 = false;
    try {
        (void)reader.next(e);
    } catch (const std::exception& err) {
        reported_line_3 = std::string(err.what()).find(":3:") != std::string::npos;
    }
    CHECK_MSG(reported_line_3, "a malformed line must be reported with its line number");
    std::remove(path.c_str());
}

FABSIM_TEST(opening_a_missing_log_throws) {
    CHECK_THROWS_AS(NdjsonFileReader("fabsim_no_such_log_12345.ndjson"), std::runtime_error);
}

FABSIM_TEST(concurrent_publishers_do_not_interleave_records) {
    // Several chamber threads publish at once; every record must survive whole.
    const std::string path = temp_path("concurrent");
    const int threads = 8;
    const int per_thread = 200;
    {
        EventBus bus;
        auto sink = std::make_shared<NdjsonFileSink>(path);
        bus.add_sink(sink);
        std::atomic<int> callbacks{0};
        bus.subscribe_all([&](const Envelope&) { callbacks.fetch_add(1); });

        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t) {
            pool.emplace_back([&bus, t] {
                Publisher pub(bus, "worker" + std::to_string(t), "FAB-A",
                              static_cast<std::uint64_t>(t));
                for (int i = 0; i < per_thread; ++i) {
                    pub.publish(EventType::EquipmentTelemetry, static_cast<double>(i), "ETCH-01",
                                telemetry_payload(0.6));
                }
            });
        }
        for (auto& th : pool)
            th.join();
        bus.flush();

        CHECK_EQ(bus.published(), std::int64_t(threads * per_thread));
        CHECK_EQ(callbacks.load(), threads * per_thread);
        CHECK_EQ(bus.subscriber_errors(), std::int64_t(0));
        CHECK_EQ(sink->events_written(), std::int64_t(threads * per_thread));
    }
    // Every line must still parse: a torn write would fail here.
    const std::vector<Envelope> back = read_ndjson_log(path);
    CHECK_EQ(back.size(), std::size_t(threads * per_thread));
    std::remove(path.c_str());
}

FABSIM_TEST(unwritable_log_path_throws) {
    CHECK_THROWS_AS(NdjsonFileSink("fabsim_no_such_dir_98765/out.ndjson"), std::runtime_error);
}

FABSIM_TEST_MAIN()

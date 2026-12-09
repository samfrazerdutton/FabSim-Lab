#include "fabsim/events.hpp"
#include "fabsim/test_harness.hpp"

#include <set>
#include <stdexcept>
#include <string>

using namespace fabsim;

namespace {

Envelope make_envelope() {
    Envelope e;
    e.event_type = EventType::EquipmentTelemetry;
    e.event_id = derive_event_id(1234, "fabtwin", 0);
    e.timestamp_utc = "2026-12-08T17:33:00.123456Z";
    e.sim_time_s = 12.5;
    e.facility_id = "FAB-A";
    e.equipment_id = "ETCH-01";
    e.sequence = 0;
    e.producer = "fabtwin";
    TelemetryPayload p;
    p.module_type = ModuleType::PlasmaEtch;
    p.sensors.push_back({"chamber_pressure", 0.665, "Pa", SensorQuality::Good});
    e.payload = p.to_json();
    return e;
}

}  // namespace

FABSIM_TEST(event_type_strings_round_trip) {
    const EventType all[] = {EventType::EquipmentTelemetry,       EventType::EquipmentStateChange,
                             EventType::WaferProcessEvent,        EventType::InspectionResult,
                             EventType::DefectStatistics,         EventType::MaintenanceAlert,
                             EventType::EncryptedAnalyticsRequest};
    std::set<std::string> names;
    for (EventType t : all) {
        const std::string s = to_string(t);
        names.insert(s);
        CHECK(event_type_from_string(s) == t);
    }
    // Every enumerator must have a distinct wire name.
    CHECK_EQ(names.size(), std::size_t(7));
    CHECK_THROWS_AS(event_type_from_string("equipment.telemetry.v2"), std::invalid_argument);
}

FABSIM_TEST(equipment_state_strings_round_trip) {
    const EquipmentState all[] = {
        EquipmentState::Offline, EquipmentState::Initializing, EquipmentState::Idle,
        EquipmentState::Ready,   EquipmentState::Processing,   EquipmentState::Paused,
        EquipmentState::Fault,   EquipmentState::Recovery,     EquipmentState::EmergencyStop};
    for (EquipmentState s : all) {
        CHECK(equipment_state_from_string(to_string(s)) == s);
    }
    CHECK_THROWS_AS(equipment_state_from_string("RUNNING"), std::invalid_argument);
}

FABSIM_TEST(identifier_validation_matches_the_schema_pattern) {
    // ^[A-Z0-9][A-Z0-9_-]{0,31}$
    CHECK(is_valid_identifier("FAB-A"));
    CHECK(is_valid_identifier("ETCH-01"));
    CHECK(is_valid_identifier("W0000000001"));
    CHECK(is_valid_identifier("A"));
    CHECK(is_valid_identifier(std::string(32, 'A')));

    CHECK(!is_valid_identifier(""));
    CHECK(!is_valid_identifier(std::string(33, 'A')));
    CHECK(!is_valid_identifier("etch-01"));  // lowercase
    CHECK(!is_valid_identifier("-ETCH"));    // leading dash
    CHECK(!is_valid_identifier("_ETCH"));    // leading underscore
    CHECK(!is_valid_identifier("ETCH 01"));  // space
    CHECK(!is_valid_identifier("ETCH.01"));  // dot
}

FABSIM_TEST(schema_major_parsing) {
    CHECK_EQ(schema_major_of("1.0.0"), 1);
    CHECK_EQ(schema_major_of("12.3.4"), 12);
    CHECK_THROWS_AS(schema_major_of("1"), std::invalid_argument);
    CHECK_THROWS_AS(schema_major_of(".1.0"), std::invalid_argument);
    CHECK_THROWS_AS(schema_major_of("v1.0.0"), std::invalid_argument);
}

FABSIM_TEST(event_ids_are_deterministic_and_distinct) {
    // Replaying a run with the same seed must reproduce the same ids, so two
    // runs can be diffed byte for byte.
    CHECK_EQ(derive_event_id(7, "fabtwin", 3), derive_event_id(7, "fabtwin", 3));
    CHECK_NE(derive_event_id(7, "fabtwin", 3), derive_event_id(8, "fabtwin", 3));
    CHECK_NE(derive_event_id(7, "fabtwin", 3), derive_event_id(7, "fabcontrol", 3));
    CHECK_NE(derive_event_id(7, "fabtwin", 3), derive_event_id(7, "fabtwin", 4));

    const std::string id = derive_event_id(7, "fabtwin", 3);
    CHECK_EQ(id.size(), std::size_t(32));
    for (char c : id) {
        CHECK((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }

    // No collisions across a realistic run length.
    std::set<std::string> seen;
    for (int i = 0; i < 20000; ++i)
        seen.insert(derive_event_id(99, "fabtwin", i));
    CHECK_EQ(seen.size(), std::size_t(20000));
}

FABSIM_TEST(timestamp_has_the_schema_shape) {
    const std::string ts = utc_timestamp_now();
    // 2026-12-08T17:33:00.123456Z
    CHECK_EQ(ts.size(), std::size_t(27));
    CHECK_EQ(ts[4], '-');
    CHECK_EQ(ts[7], '-');
    CHECK_EQ(ts[10], 'T');
    CHECK_EQ(ts[13], ':');
    CHECK_EQ(ts[16], ':');
    CHECK_EQ(ts[19], '.');
    CHECK_EQ(ts[26], 'Z');
}

FABSIM_TEST(envelope_round_trips_through_json) {
    const Envelope e = make_envelope();
    const Json j = e.to_json();
    const Envelope back = Envelope::from_json(j);
    CHECK_EQ(back.schema_version, e.schema_version);
    CHECK(back.event_type == e.event_type);
    CHECK_EQ(back.event_id, e.event_id);
    CHECK_EQ(back.timestamp_utc, e.timestamp_utc);
    CHECK_NEAR(back.sim_time_s, e.sim_time_s, 0.0);
    CHECK_EQ(back.facility_id, e.facility_id);
    CHECK_EQ(back.equipment_id, e.equipment_id);
    CHECK_EQ(back.sequence, e.sequence);
    CHECK_EQ(back.payload, e.payload);
    // And the serialized form is stable.
    CHECK_EQ(back.to_json().dump(), j.dump());
}

FABSIM_TEST(envelope_omits_equipment_id_for_facility_events) {
    Envelope e = make_envelope();
    e.equipment_id.clear();
    const Json j = e.to_json();
    CHECK(!j.contains("equipment_id"));
    CHECK_EQ(Envelope::from_json(j).equipment_id, std::string(""));
}

FABSIM_TEST(envelope_rejects_invalid_fields) {
    {
        Envelope e = make_envelope();
        e.facility_id = "fab-a";  // lowercase
        CHECK_THROWS_AS(e.to_json(), std::invalid_argument);
    }
    {
        Envelope e = make_envelope();
        e.equipment_id = "ETCH 01";  // space
        CHECK_THROWS_AS(e.to_json(), std::invalid_argument);
    }
    {
        Envelope e = make_envelope();
        e.event_id = "tooshort";
        CHECK_THROWS_AS(e.to_json(), std::invalid_argument);
    }
    {
        Envelope e = make_envelope();
        e.sim_time_s = -1.0;
        CHECK_THROWS_AS(e.to_json(), std::invalid_argument);
    }
    {
        Envelope e = make_envelope();
        e.sequence = -1;
        CHECK_THROWS_AS(e.to_json(), std::invalid_argument);
    }
    {
        Envelope e = make_envelope();
        e.payload = Json(42);  // not an object
        CHECK_THROWS_AS(e.to_json(), std::invalid_argument);
    }
}

FABSIM_TEST(envelope_rejects_a_foreign_schema_major) {
    Envelope e = make_envelope();
    Json j = e.to_json();
    j["schema_version"] = "2.0.0";
    CHECK_THROWS_AS(Envelope::from_json(j), std::invalid_argument);
    // A newer minor of the same major is accepted: consumers must tolerate
    // added optional fields.
    j["schema_version"] = "1.7.3";
    CHECK_EQ(Envelope::from_json(j).schema_version, std::string("1.7.3"));
}

FABSIM_TEST(telemetry_payload_shape) {
    TelemetryPayload p;
    p.module_type = ModuleType::PlasmaEtch;
    p.recipe_step = "main_etch";
    p.wafer_id = "W0001";
    p.sensors.push_back({"chamber_pressure", 0.665, "Pa", SensorQuality::Good});
    p.sensors.push_back({"rf_forward_power", 1500.0, "W", SensorQuality::Degraded});

    const Json j = p.to_json();
    CHECK_EQ(j.at("module_type").as_string(), std::string("plasma_etch"));
    CHECK_EQ(j.at("recipe_step").as_string(), std::string("main_etch"));
    CHECK_EQ(j.at("wafer_id").as_string(), std::string("W0001"));
    const Json& s = j.at("sensors");
    CHECK_EQ(s.size(), std::size_t(2));
    CHECK_NEAR(s.at("chamber_pressure").at("value").as_double(), 0.665, 0.0);
    CHECK_EQ(s.at("chamber_pressure").at("unit").as_string(), std::string("Pa"));
    CHECK_EQ(s.at("rf_forward_power").at("quality").as_string(), std::string("degraded"));
}

FABSIM_TEST(telemetry_payload_validates) {
    {
        TelemetryPayload p;  // no sensors
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        TelemetryPayload p;
        p.sensors.push_back({"p", 1.0, "pascals", SensorQuality::Good});  // bad unit
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        TelemetryPayload p;
        p.sensors.push_back({"", 1.0, "Pa", SensorQuality::Good});  // empty name
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        TelemetryPayload p;
        p.wafer_id = "wafer one";  // invalid identifier
        p.sensors.push_back({"p", 1.0, "Pa", SensorQuality::Good});
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
}

FABSIM_TEST(state_change_payload_shape_and_invariants) {
    {
        StateChangePayload p;
        p.from_state = EquipmentState::Idle;
        p.to_state = EquipmentState::Ready;
        p.trigger = "cmd.initialize";
        p.accepted = true;
        const Json j = p.to_json();
        CHECK_EQ(j.at("from_state").as_string(), std::string("IDLE"));
        CHECK_EQ(j.at("to_state").as_string(), std::string("READY"));
        CHECK_EQ(j.at("accepted").as_bool(), true);
        CHECK(!j.contains("reject_reason"));
    }
    {
        StateChangePayload p;
        p.from_state = EquipmentState::Idle;
        p.to_state = EquipmentState::Idle;
        p.trigger = "cmd.start";
        p.accepted = false;
        p.reject_reason = "chamber pressure above the recipe limit";
        p.interlocks_violated = {"pressure_window"};
        const Json j = p.to_json();
        CHECK_EQ(j.at("accepted").as_bool(), false);
        CHECK_EQ(j.at("reject_reason").as_string(), p.reject_reason);
        CHECK_EQ(j.at("interlocks_violated").size(), std::size_t(1));
    }
    {
        StateChangePayload p;  // no trigger
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        // A rejected transition that claims to have moved state is a bug in
        // the state machine, not a representable event.
        StateChangePayload p;
        p.from_state = EquipmentState::Idle;
        p.to_state = EquipmentState::Processing;
        p.trigger = "cmd.start";
        p.accepted = false;
        p.reject_reason = "why";
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        StateChangePayload p;
        p.trigger = "cmd.start";
        p.accepted = false;  // missing reason
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        StateChangePayload p;
        p.trigger = "cmd.start";
        p.accepted = true;
        p.reject_reason = "should not be here";
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
}

FABSIM_TEST(wafer_event_payload_shape_and_invariants) {
    {
        WaferEventPayload p;
        p.wafer_id = "W0001";
        p.lot_id = "LOT-A";
        p.slot = 3;
        p.stage = WaferStage::RecipeComplete;
        p.recipe_id = "oxide_etch_v3";
        p.has_duration = true;
        p.duration_s = 61.25;
        p.result.present = true;
        p.result.has_etch_depth = true;
        p.result.etch_depth_nm = 498.2;
        p.result.uniformity_pct = 1.4;
        p.result.mean_deviation_pct = -0.36;
        p.result.within_spec = true;
        const Json j = p.to_json();
        CHECK_EQ(j.at("stage").as_string(), std::string("recipe_complete"));
        CHECK_EQ(j.at("slot").as_int(), 3);
        CHECK_NEAR(j.at("duration_s").as_double(), 61.25, 0.0);
        const Json& r = j.at("process_result");
        CHECK_NEAR(r.at("etch_depth_nm").as_double(), 498.2, 0.0);
        CHECK(!r.contains("film_thickness_nm"));
        CHECK_EQ(r.at("within_spec").as_bool(), true);
    }
    {
        WaferEventPayload p;
        p.wafer_id = "W0001";
        p.lot_id = "LOT-A";
        p.slot = 0;  // out of FOUP range
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
        p.slot = 26;
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        WaferEventPayload p;
        p.wafer_id = "W0001";
        p.lot_id = "LOT-A";
        p.stage = WaferStage::Aborted;  // no abort_reason
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        // process_result only belongs on recipe_complete.
        WaferEventPayload p;
        p.wafer_id = "W0001";
        p.lot_id = "LOT-A";
        p.stage = WaferStage::Processing;
        p.result.present = true;
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
    {
        WaferEventPayload p;
        p.wafer_id = "W0001";
        p.lot_id = "LOT-A";
        p.has_duration = true;
        p.duration_s = -1.0;
        CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
    }
}

FABSIM_TEST(all_wafer_stage_names_are_distinct) {
    const WaferStage all[] = {
        WaferStage::Queued,          WaferStage::LoadlockEnter,    WaferStage::RobotTransferIn,
        WaferStage::ChamberPumpdown, WaferStage::RecipeStabilize,  WaferStage::Processing,
        WaferStage::RecipeComplete,  WaferStage::ChamberVent,      WaferStage::RobotTransferOut,
        WaferStage::LoadlockExit,    WaferStage::InspectionQueued, WaferStage::Complete,
        WaferStage::Aborted};
    std::set<std::string> names;
    for (WaferStage s : all)
        names.insert(to_string(s));
    CHECK_EQ(names.size(), std::size_t(13));
}

FABSIM_TEST(all_module_type_names_are_distinct) {
    const ModuleType all[] = {ModuleType::PlasmaEtch,  ModuleType::Deposition,
                              ModuleType::WaferRobot,  ModuleType::VacuumSystem,
                              ModuleType::GasDelivery, ModuleType::ThermalControl};
    std::set<std::string> names;
    for (ModuleType t : all)
        names.insert(to_string(t));
    CHECK_EQ(names.size(), std::size_t(6));
}

namespace {

EncryptedAnalyticsRequestPayload make_analytics_request() {
    EncryptedAnalyticsRequestPayload p;
    p.request_id = "AGG-0001";
    p.scheme.backend = "openfhe_cpu";
    p.scheme.ring_dimension = 8192;
    p.scheme.scaling_bits = 45;
    p.metric_names = {"defects_per_wafer", "reject_rate"};
    p.slot_count = 2;
    p.ciphertext.encoding = "raw_file";
    p.ciphertext.path = "runs/fabcrypt_ct_0001.bin";
    p.ciphertext.bytes_len = 2048;
    p.ciphertext.digest_sha256 = std::string(64, 'a');
    return p;
}

}  // namespace

FABSIM_TEST(encrypted_analytics_request_round_trips_its_required_fields) {
    const Json j = make_analytics_request().to_json();
    CHECK_EQ(j.at("request_id").as_string(), std::string("AGG-0001"));
    CHECK_EQ(j.at("scheme").at("name").as_string(), std::string("CKKS"));
    CHECK_EQ(j.at("scheme").at("backend").as_string(), std::string("openfhe_cpu"));
    CHECK_EQ(j.at("slot_count").as_int(), std::int64_t(2));
    CHECK_EQ(j.at("ciphertext").at("encoding").as_string(), std::string("raw_file"));
    CHECK(!j.contains("weight"));  // optional and unset: must not appear at all
}

FABSIM_TEST(encrypted_analytics_request_carries_an_optional_weight_when_set) {
    EncryptedAnalyticsRequestPayload p = make_analytics_request();
    p.has_weight = true;
    p.weight = 25.0;
    CHECK_EQ(p.to_json().at("weight").as_double(), 25.0);
}

FABSIM_TEST(encrypted_analytics_request_rejects_an_unknown_backend) {
    EncryptedAnalyticsRequestPayload p = make_analytics_request();
    p.scheme.backend = "quantum_annealer";
    CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
}

FABSIM_TEST(encrypted_analytics_request_rejects_a_malformed_digest) {
    EncryptedAnalyticsRequestPayload p = make_analytics_request();
    p.ciphertext.digest_sha256 = "too-short";
    CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
}

FABSIM_TEST(encrypted_analytics_request_rejects_raw_file_encoding_with_no_path) {
    EncryptedAnalyticsRequestPayload p = make_analytics_request();
    p.ciphertext.path.clear();
    CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
}

FABSIM_TEST(encrypted_analytics_request_rejects_an_empty_metric_name_list) {
    EncryptedAnalyticsRequestPayload p = make_analytics_request();
    p.metric_names.clear();
    CHECK_THROWS_AS(p.to_json(), std::invalid_argument);
}

FABSIM_TEST_MAIN()

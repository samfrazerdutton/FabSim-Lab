// FabSim-Lab shared: the event envelope and the typed payload builders.
//
// This header is the C++ half of the cross-project contract defined by
// shared/schemas/v1/*.schema.json. The schemas are the source of truth; this
// code is written to match them and is checked against them by
// tests/test_schema_conformance.py, which validates events this code actually
// emits. If you change one, change the other and run that test.

#ifndef FABSIM_EVENTS_HPP
#define FABSIM_EVENTS_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/json.hpp"

namespace fabsim {

// Bumped per shared/schemas/v1/README.md rules. Producers stamp this; consumers
// must reject a major version they do not implement.
inline constexpr const char* kSchemaVersion = "1.1.0";
inline constexpr int kSchemaMajor = 1;

enum class EventType {
    EquipmentTelemetry,
    EquipmentStateChange,
    WaferProcessEvent,
    InspectionResult,
    DefectStatistics,
    MaintenanceAlert,
    EncryptedAnalyticsRequest,
};

// Major component of a MAJOR.MINOR.PATCH schema version string. Throws
// std::invalid_argument on a malformed version.
int schema_major_of(const std::string& version);

// The wire strings in shared/schemas/v1/envelope.schema.json's event_type enum.
const char* to_string(EventType t);
// Throws std::invalid_argument on an unknown string, rather than guessing.
EventType event_type_from_string(const std::string& s);

// Identifiers are validated against the schema pattern ^[A-Z0-9][A-Z0-9_-]{0,31}$
// at construction time. A simulation that silently emits an unroutable
// equipment id is worse than one that fails loudly at startup.
bool is_valid_identifier(const std::string& s);

struct Envelope {
    std::string schema_version = kSchemaVersion;
    EventType event_type = EventType::EquipmentTelemetry;
    std::string event_id;       // 32 lowercase hex chars
    std::string timestamp_utc;  // RFC 3339 UTC, microsecond precision
    double sim_time_s = 0.0;
    std::string facility_id;
    std::string equipment_id;  // empty means facility-level
    std::int64_t sequence = 0;
    // Which Publisher emitted this (e.g. "fabtwin", "fabcontrol",
    // "wafervision"). sequence is monotonic *per producer*, not per facility
    // or per event_type -- several producers share one facility's event
    // stream (FabTwin and FabControl both publish equipment.telemetry), so a
    // consumer needs this field to know which sequence run a given event
    // belongs to. Added when a second real producer (WaferVision) started
    // sharing a bus with FabTwin and exposed that the invariant had no way
    // to be checked externally without it.
    std::string producer;
    Json payload = Json::object();

    Json to_json() const;
    static Envelope from_json(const Json& j);
    std::string to_ndjson_line() const { return to_json().dump(-1); }
};

// Wall-clock timestamp in the schema's exact format.
std::string utc_timestamp_now();

// Deterministic event id: a 128-bit value derived from the run seed, the
// producer name and the sequence number, rendered as 32 lowercase hex chars.
// Deliberately NOT a random UUID: replaying a run with the same seed must
// reproduce the same ids so that two runs can be diffed byte for byte.
std::string derive_event_id(std::uint64_t run_seed, const std::string& producer,
                            std::int64_t sequence);

// ---------------------------------------------------------------------------
// Typed payload builders
//
// Each returns a Json object conforming to the matching payload schema. They
// validate what the schema constrains (enums, required fields, identifier
// patterns) and throw std::invalid_argument on violation, so a producer bug
// surfaces at the emission site instead of in a consumer hours later.
// ---------------------------------------------------------------------------

enum class ModuleType {
    PlasmaEtch,
    Deposition,
    WaferRobot,
    VacuumSystem,
    GasDelivery,
    ThermalControl
};
const char* to_string(ModuleType t);

enum class SensorQuality { Good, Degraded, Stale, Invalid };
const char* to_string(SensorQuality q);

struct SensorReading {
    std::string name;
    double value = 0.0;
    std::string unit;  // must be one of the schema's unit enum
    SensorQuality quality = SensorQuality::Good;
};

struct TelemetryPayload {
    ModuleType module_type = ModuleType::PlasmaEtch;
    std::string recipe_step;  // optional
    std::string wafer_id;     // optional
    std::vector<SensorReading> sensors;

    Json to_json() const;
};

// Equipment control states, matching equipment_state_change.schema.json.
enum class EquipmentState {
    Offline,
    Initializing,
    Idle,
    Ready,
    Processing,
    Paused,
    Fault,
    Recovery,
    EmergencyStop,
};
const char* to_string(EquipmentState s);
EquipmentState equipment_state_from_string(const std::string& s);

struct StateChangePayload {
    EquipmentState from_state = EquipmentState::Offline;
    EquipmentState to_state = EquipmentState::Offline;
    std::string trigger;
    bool accepted = true;
    std::string reject_reason;                     // only when !accepted
    std::vector<std::string> interlocks_violated;  // optional

    Json to_json() const;
};

// Wafer lifecycle stages, matching wafer_process_event.schema.json.
enum class WaferStage {
    Queued,
    LoadlockEnter,
    RobotTransferIn,
    ChamberPumpdown,
    RecipeStabilize,
    Processing,
    RecipeComplete,
    ChamberVent,
    RobotTransferOut,
    LoadlockExit,
    InspectionQueued,
    Complete,
    Aborted,
};
const char* to_string(WaferStage s);

struct ProcessResult {
    bool present = false;
    bool has_etch_depth = false;
    double etch_depth_nm = 0.0;
    bool has_film_thickness = false;
    double film_thickness_nm = 0.0;
    double uniformity_pct = 0.0;
    double mean_deviation_pct = 0.0;
    bool within_spec = true;
};

struct WaferEventPayload {
    std::string wafer_id;
    std::string lot_id;
    int slot = 1;  // 1..25
    WaferStage stage = WaferStage::Queued;
    std::string recipe_id;
    bool has_duration = false;
    double duration_s = 0.0;
    ProcessResult result;
    std::string abort_reason;

    Json to_json() const;
};

// Matching inspection_result.schema.json. image_source is one of
// "synthetic_generator", "file" or "fabtwin_stream" -- there is no real
// inspection data path, and the schema's own description says so.
struct InspectionImageInfo {
    int width = 0;
    int height = 0;
    std::string source;
    std::string path;  // optional
};

struct InspectionDefect {
    int defect_id = 0;
    std::string klass;  // the schema's "class"; renamed because class is a keyword
    double centroid_x_px = 0.0;
    double centroid_y_px = 0.0;
    int bbox_x_px = 0, bbox_y_px = 0, bbox_w_px = 0, bbox_h_px = 0;
    int area_px = 0;
    bool has_elongation = false;
    double elongation = 0.0;
    bool has_mean_intensity = false;
    double mean_intensity = 0.0;
    double confidence = 0.0;
    bool has_radial_zone = false;
    int radial_zone = 0;
};

struct InspectionResultPayload {
    std::string wafer_id;
    std::string lot_id;  // optional
    InspectionImageInfo image;
    std::string backend;  // optional: cpu_scalar | cpu_openmp | cuda
    std::vector<InspectionDefect> defects;
    std::string disposition;  // pass | review | reject
    std::vector<std::pair<std::string, double>> timing_ms;

    Json to_json() const;
};

// Matching defect_statistics.schema.json.
struct DefectStatisticsPayload {
    double window_start_sim_time_s = 0.0;
    double window_end_sim_time_s = 0.0;
    std::string window_lot_id;  // optional
    std::int64_t wafers_inspected = 0;
    std::vector<std::pair<std::string, double>> metrics;  // required, at least one entry
    std::vector<std::pair<std::string, std::int64_t>> defects_by_class;  // optional
    std::vector<double> radial_density;                                  // optional

    Json to_json() const;
};

// Matching encrypted_analytics_request.schema.json. One facility's
// contribution to a cross-facility aggregate; the ciphertext itself is
// opaque here too -- this struct carries only what the schema says may be
// in the clear.
struct EncryptedAnalyticsScheme {
    std::string backend;  // openfhe_cpu | gpu_resident_library | reference_cpu
    std::int64_t ring_dimension = 0;
    std::int64_t scaling_bits = 0;
    bool has_multiplicative_depth = false;
    std::int64_t multiplicative_depth = 0;
};

struct EncryptedAnalyticsCiphertext {
    std::string encoding;  // raw_file | base64
    std::string path;      // required when encoding == raw_file
    std::string data;      // required when encoding == base64
    std::int64_t bytes_len = 0;
    std::string digest_sha256;  // 64 lowercase hex chars; integrity only, not authentication
};

struct EncryptedAnalyticsRequestPayload {
    std::string request_id;
    EncryptedAnalyticsScheme scheme;
    std::vector<std::string> metric_names;
    std::int64_t slot_count = 0;
    EncryptedAnalyticsCiphertext ciphertext;
    bool has_weight = false;
    double weight = 0.0;

    Json to_json() const;
};

}  // namespace fabsim

#endif  // FABSIM_EVENTS_HPP

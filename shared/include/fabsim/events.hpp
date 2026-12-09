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
inline constexpr const char* kSchemaVersion = "1.0.0";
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

}  // namespace fabsim

#endif  // FABSIM_EVENTS_HPP

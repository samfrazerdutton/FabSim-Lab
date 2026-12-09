#include "fabsim/events.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>

#include "fabsim/rng.hpp"

namespace fabsim {
namespace {

[[noreturn]] void invalid(const std::string& msg) {
    throw std::invalid_argument("fabsim/events: " + msg);
}

void require_identifier(const std::string& value, const char* field) {
    if (!is_valid_identifier(value)) {
        invalid(std::string(field) + " '" + value +
                "' does not match the schema pattern ^[A-Z0-9][A-Z0-9_-]{0,31}$");
    }
}

// Units permitted by equipment_telemetry.schema.json. Checked here so a typo
// in a unit string fails at the emitting module rather than silently producing
// an event that the schema conformance test rejects much later.
bool is_valid_unit(const std::string& u) {
    static const char* kUnits[] = {"Pa", "mTorr", "K",    "degC", "sccm", "W",     "V",    "A",
                                   "mm", "deg",   "m_s2", "rpm",  "s",    "ratio", "count"};
    for (const char* k : kUnits) {
        if (u == k) return true;
    }
    return false;
}

}  // namespace

int schema_major_of(const std::string& version) {
    std::size_t dot = version.find('.');
    if (dot == std::string::npos || dot == 0) {
        invalid("schema_version '" + version + "' is not MAJOR.MINOR.PATCH");
    }
    int major = 0;
    for (std::size_t i = 0; i < dot; ++i) {
        char c = version[i];
        if (c < '0' || c > '9')
            invalid("schema_version '" + version + "' has a non-numeric major part");
        major = major * 10 + (c - '0');
    }
    return major;
}

const char* to_string(EventType t) {
    switch (t) {
        case EventType::EquipmentTelemetry: return "equipment.telemetry";
        case EventType::EquipmentStateChange: return "equipment.state_change";
        case EventType::WaferProcessEvent: return "wafer.process_event";
        case EventType::InspectionResult: return "inspection.result";
        case EventType::DefectStatistics: return "defect.statistics";
        case EventType::MaintenanceAlert: return "maintenance.alert";
        case EventType::EncryptedAnalyticsRequest: return "analytics.encrypted_request";
    }
    invalid("unknown EventType value");
}

EventType event_type_from_string(const std::string& s) {
    if (s == "equipment.telemetry") return EventType::EquipmentTelemetry;
    if (s == "equipment.state_change") return EventType::EquipmentStateChange;
    if (s == "wafer.process_event") return EventType::WaferProcessEvent;
    if (s == "inspection.result") return EventType::InspectionResult;
    if (s == "defect.statistics") return EventType::DefectStatistics;
    if (s == "maintenance.alert") return EventType::MaintenanceAlert;
    if (s == "analytics.encrypted_request") return EventType::EncryptedAnalyticsRequest;
    invalid("unknown event_type '" + s + "'");
}

bool is_valid_identifier(const std::string& s) {
    if (s.empty() || s.size() > 32) return false;
    auto is_alnum_upper = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    if (!is_alnum_upper(s[0])) return false;
    for (std::size_t i = 1; i < s.size(); ++i) {
        char c = s[i];
        if (!is_alnum_upper(c) && c != '_' && c != '-') return false;
    }
    return true;
}

const char* to_string(ModuleType t) {
    switch (t) {
        case ModuleType::PlasmaEtch: return "plasma_etch";
        case ModuleType::Deposition: return "deposition";
        case ModuleType::WaferRobot: return "wafer_robot";
        case ModuleType::VacuumSystem: return "vacuum_system";
        case ModuleType::GasDelivery: return "gas_delivery";
        case ModuleType::ThermalControl: return "thermal_control";
    }
    invalid("unknown ModuleType value");
}

const char* to_string(SensorQuality q) {
    switch (q) {
        case SensorQuality::Good: return "good";
        case SensorQuality::Degraded: return "degraded";
        case SensorQuality::Stale: return "stale";
        case SensorQuality::Invalid: return "invalid";
    }
    invalid("unknown SensorQuality value");
}

const char* to_string(EquipmentState s) {
    switch (s) {
        case EquipmentState::Offline: return "OFFLINE";
        case EquipmentState::Initializing: return "INITIALIZING";
        case EquipmentState::Idle: return "IDLE";
        case EquipmentState::Ready: return "READY";
        case EquipmentState::Processing: return "PROCESSING";
        case EquipmentState::Paused: return "PAUSED";
        case EquipmentState::Fault: return "FAULT";
        case EquipmentState::Recovery: return "RECOVERY";
        case EquipmentState::EmergencyStop: return "EMERGENCY_STOP";
    }
    invalid("unknown EquipmentState value");
}

EquipmentState equipment_state_from_string(const std::string& s) {
    if (s == "OFFLINE") return EquipmentState::Offline;
    if (s == "INITIALIZING") return EquipmentState::Initializing;
    if (s == "IDLE") return EquipmentState::Idle;
    if (s == "READY") return EquipmentState::Ready;
    if (s == "PROCESSING") return EquipmentState::Processing;
    if (s == "PAUSED") return EquipmentState::Paused;
    if (s == "FAULT") return EquipmentState::Fault;
    if (s == "RECOVERY") return EquipmentState::Recovery;
    if (s == "EMERGENCY_STOP") return EquipmentState::EmergencyStop;
    invalid("unknown equipment state '" + s + "'");
}

const char* to_string(WaferStage s) {
    switch (s) {
        case WaferStage::Queued: return "queued";
        case WaferStage::LoadlockEnter: return "loadlock_enter";
        case WaferStage::RobotTransferIn: return "robot_transfer_in";
        case WaferStage::ChamberPumpdown: return "chamber_pumpdown";
        case WaferStage::RecipeStabilize: return "recipe_stabilize";
        case WaferStage::Processing: return "processing";
        case WaferStage::RecipeComplete: return "recipe_complete";
        case WaferStage::ChamberVent: return "chamber_vent";
        case WaferStage::RobotTransferOut: return "robot_transfer_out";
        case WaferStage::LoadlockExit: return "loadlock_exit";
        case WaferStage::InspectionQueued: return "inspection_queued";
        case WaferStage::Complete: return "complete";
        case WaferStage::Aborted: return "aborted";
    }
    invalid("unknown WaferStage value");
}

std::string utc_timestamp_now() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto secs = time_point_cast<seconds>(now);
    const auto usec = duration_cast<microseconds>(now - secs).count();
    const std::time_t tt = system_clock::to_time_t(secs);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d.%06lldZ", tm.tm_year + 1900,
                  tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                  static_cast<long long>(usec));
    return buf;
}

std::string derive_event_id(std::uint64_t run_seed, const std::string& producer,
                            std::int64_t sequence) {
    // Mix run seed, producer identity and sequence into 128 bits. Two
    // SplitMix64 draws from a state seeded by all three inputs.
    std::uint64_t state = run_seed ^ hash_label(producer) ^
                          (static_cast<std::uint64_t>(sequence) * 0x9E3779B97F4A7C15ULL);
    const std::uint64_t hi = splitmix64(state);
    const std::uint64_t lo = splitmix64(state);
    char buf[33];
    std::snprintf(buf, sizeof buf, "%016llx%016llx", static_cast<unsigned long long>(hi),
                  static_cast<unsigned long long>(lo));
    return buf;
}

Json Envelope::to_json() const {
    if (event_id.size() != 32)
        invalid("event_id must be 32 hex characters, got " + std::to_string(event_id.size()));
    require_identifier(facility_id, "facility_id");
    if (!equipment_id.empty()) require_identifier(equipment_id, "equipment_id");
    if (sim_time_s < 0.0) invalid("sim_time_s must be non-negative");
    if (sequence < 0) invalid("sequence must be non-negative");
    if (!payload.is_object()) invalid("payload must be a JSON object");

    Json j = Json::object();
    j["schema_version"] = schema_version;
    j["event_type"] = to_string(event_type);
    j["event_id"] = event_id;
    j["timestamp_utc"] = timestamp_utc.empty() ? utc_timestamp_now() : timestamp_utc;
    j["sim_time_s"] = sim_time_s;
    j["facility_id"] = facility_id;
    if (!equipment_id.empty()) j["equipment_id"] = equipment_id;
    j["sequence"] = sequence;
    j["payload"] = payload;
    return j;
}

Envelope Envelope::from_json(const Json& j) {
    Envelope e;
    e.schema_version = j.at("schema_version").as_string();
    // Reject an incompatible major version instead of trying to interpret it.
    if (schema_major_of(e.schema_version) != kSchemaMajor) {
        invalid("unsupported schema_version '" + e.schema_version +
                "'; this build implements major " + std::to_string(kSchemaMajor));
    }
    e.event_type = event_type_from_string(j.at("event_type").as_string());
    e.event_id = j.at("event_id").as_string();
    e.timestamp_utc = j.at("timestamp_utc").as_string();
    e.sim_time_s = j.at("sim_time_s").as_double();
    e.facility_id = j.at("facility_id").as_string();
    e.equipment_id = j.string_or("equipment_id", "");
    e.sequence = j.at("sequence").as_int();
    e.payload = j.at("payload");
    return e;
}

Json TelemetryPayload::to_json() const {
    if (sensors.empty()) invalid("telemetry payload needs at least one sensor reading");
    Json j = Json::object();
    j["module_type"] = to_string(module_type);
    if (!recipe_step.empty()) j["recipe_step"] = recipe_step;
    if (!wafer_id.empty()) {
        require_identifier(wafer_id, "wafer_id");
        j["wafer_id"] = wafer_id;
    }
    Json s = Json::object();
    for (const auto& r : sensors) {
        if (r.name.empty()) invalid("sensor name must not be empty");
        if (!is_valid_unit(r.unit))
            invalid("sensor '" + r.name + "' has unit '" + r.unit +
                    "' which is not in the schema's unit enum");
        Json entry = Json::object();
        entry["value"] = r.value;
        entry["unit"] = r.unit;
        entry["quality"] = to_string(r.quality);
        s[r.name] = entry;
    }
    j["sensors"] = s;
    return j;
}

Json StateChangePayload::to_json() const {
    if (trigger.empty()) invalid("state change needs a trigger");
    if (!accepted && reject_reason.empty())
        invalid("a rejected state change must carry a reject_reason");
    if (accepted && !reject_reason.empty())
        invalid("an accepted state change must not carry a reject_reason");
    if (!accepted && from_state != to_state) {
        invalid("a rejected state change must leave to_state equal to from_state");
    }
    Json j = Json::object();
    j["from_state"] = to_string(from_state);
    j["to_state"] = to_string(to_state);
    j["trigger"] = trigger;
    j["accepted"] = accepted;
    if (!reject_reason.empty()) j["reject_reason"] = reject_reason;
    if (!interlocks_violated.empty()) {
        Json arr = Json::array();
        for (const auto& name : interlocks_violated)
            arr.push_back(name);
        j["interlocks_violated"] = arr;
    }
    return j;
}

Json WaferEventPayload::to_json() const {
    require_identifier(wafer_id, "wafer_id");
    require_identifier(lot_id, "lot_id");
    if (slot < 1 || slot > 25)
        invalid("slot must be 1..25 for a 300 mm FOUP, got " + std::to_string(slot));
    if (stage == WaferStage::Aborted && abort_reason.empty()) {
        invalid("an aborted wafer event must carry an abort_reason");
    }
    if (result.present && stage != WaferStage::RecipeComplete) {
        invalid("process_result is only valid on a recipe_complete event");
    }

    Json j = Json::object();
    j["wafer_id"] = wafer_id;
    j["lot_id"] = lot_id;
    j["slot"] = slot;
    j["stage"] = to_string(stage);
    if (!recipe_id.empty()) j["recipe_id"] = recipe_id;
    if (has_duration) {
        if (duration_s < 0.0) invalid("duration_s must be non-negative");
        j["duration_s"] = duration_s;
    }
    if (result.present) {
        Json r = Json::object();
        if (result.has_etch_depth) r["etch_depth_nm"] = result.etch_depth_nm;
        if (result.has_film_thickness) r["film_thickness_nm"] = result.film_thickness_nm;
        r["uniformity_pct"] = result.uniformity_pct;
        r["mean_deviation_pct"] = result.mean_deviation_pct;
        r["within_spec"] = result.within_spec;
        j["process_result"] = r;
    }
    if (!abort_reason.empty()) j["abort_reason"] = abort_reason;
    return j;
}

}  // namespace fabsim

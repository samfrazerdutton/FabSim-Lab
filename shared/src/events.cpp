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

// Producer names are a separate, lowercase namespace from the facility/
// equipment identifier pattern (which is uppercase) -- "fabtwin", not
// "FABTWIN". Kept intentionally small and distinct from is_valid_identifier
// rather than relaxing that pattern to cover both cases.
bool is_valid_producer_name(const std::string& s) {
    if (s.empty() || s.size() > 32) return false;
    auto is_lower_alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (!(s[0] >= 'a' && s[0] <= 'z')) return false;
    for (char c : s) {
        if (!is_lower_alnum(c) && c != '_') return false;
    }
    return true;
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
    if (!is_valid_producer_name(producer)) {
        invalid("producer '" + producer +
                "' does not match the schema pattern ^[a-z][a-z0-9_]{0,31}$");
    }

    Json j = Json::object();
    j["schema_version"] = schema_version;
    j["event_type"] = to_string(event_type);
    j["event_id"] = event_id;
    j["timestamp_utc"] = timestamp_utc.empty() ? utc_timestamp_now() : timestamp_utc;
    j["sim_time_s"] = sim_time_s;
    j["facility_id"] = facility_id;
    if (!equipment_id.empty()) j["equipment_id"] = equipment_id;
    j["sequence"] = sequence;
    j["producer"] = producer;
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
    e.producer = j.at("producer").as_string();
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

namespace {

bool one_of(const std::string& value, std::initializer_list<const char*> allowed) {
    for (const char* a : allowed) {
        if (value == a) return true;
    }
    return false;
}

}  // namespace

Json InspectionResultPayload::to_json() const {
    require_identifier(wafer_id, "wafer_id");
    if (!lot_id.empty()) require_identifier(lot_id, "lot_id");
    if (image.width < 1 || image.height < 1)
        invalid("image.width and image.height must be positive");
    if (!one_of(image.source, {"synthetic_generator", "file", "fabtwin_stream"})) {
        invalid("image.source '" + image.source + "' is not one of the schema's enum values");
    }
    if (!backend.empty() && !one_of(backend, {"cpu_scalar", "cpu_openmp", "cuda"})) {
        invalid("backend '" + backend + "' is not one of the schema's enum values");
    }
    if (!one_of(disposition, {"pass", "review", "reject"})) {
        invalid("disposition '" + disposition + "' is not one of the schema's enum values");
    }
    if (timing_ms.empty()) invalid("inspection result needs at least one timing_ms entry");

    Json j = Json::object();
    j["wafer_id"] = wafer_id;
    if (!lot_id.empty()) j["lot_id"] = lot_id;

    Json img = Json::object();
    img["width"] = static_cast<std::int64_t>(image.width);
    img["height"] = static_cast<std::int64_t>(image.height);
    img["source"] = image.source;
    if (!image.path.empty()) img["path"] = image.path;
    j["image"] = img;

    if (!backend.empty()) j["backend"] = backend;

    Json defect_arr = Json::array();
    for (const InspectionDefect& d : defects) {
        if (!one_of(d.klass, {"scratch", "particle", "surface_irregularity", "pattern_anomaly",
                              "missing_region", "unclassified"})) {
            invalid("defect class '" + d.klass + "' is not one of the schema's enum values");
        }
        if (d.area_px < 1) invalid("defect area_px must be positive");
        if (d.confidence < 0.0 || d.confidence > 1.0) invalid("defect confidence must be 0..1");

        Json dj = Json::object();
        dj["defect_id"] = static_cast<std::int64_t>(d.defect_id);
        dj["class"] = d.klass;
        Json centroid = Json::array();
        centroid.push_back(d.centroid_x_px);
        centroid.push_back(d.centroid_y_px);
        dj["centroid_px"] = centroid;
        Json bbox = Json::array();
        bbox.push_back(static_cast<std::int64_t>(d.bbox_x_px));
        bbox.push_back(static_cast<std::int64_t>(d.bbox_y_px));
        bbox.push_back(static_cast<std::int64_t>(d.bbox_w_px));
        bbox.push_back(static_cast<std::int64_t>(d.bbox_h_px));
        dj["bbox_px"] = bbox;
        dj["area_px"] = static_cast<std::int64_t>(d.area_px);
        if (d.has_elongation) dj["elongation"] = d.elongation;
        if (d.has_mean_intensity) dj["mean_intensity"] = d.mean_intensity;
        dj["confidence"] = d.confidence;
        if (d.has_radial_zone) dj["radial_zone"] = static_cast<std::int64_t>(d.radial_zone);
        defect_arr.push_back(dj);
    }
    j["defects"] = defect_arr;
    j["disposition"] = disposition;

    Json timing = Json::object();
    for (const auto& [name, ms] : timing_ms) {
        if (ms < 0.0) invalid("timing_ms['" + name + "'] must be non-negative");
        timing[name] = ms;
    }
    j["timing_ms"] = timing;
    return j;
}

Json DefectStatisticsPayload::to_json() const {
    if (window_start_sim_time_s < 0.0 || window_end_sim_time_s < 0.0) {
        invalid("defect statistics window times must be non-negative");
    }
    if (wafers_inspected < 0) invalid("wafers_inspected must be non-negative");
    if (metrics.empty()) invalid("defect statistics needs at least one metric");

    Json j = Json::object();
    Json window = Json::object();
    window["start_sim_time_s"] = window_start_sim_time_s;
    window["end_sim_time_s"] = window_end_sim_time_s;
    if (!window_lot_id.empty()) window["lot_id"] = window_lot_id;
    j["window"] = window;
    j["wafers_inspected"] = wafers_inspected;

    Json metrics_obj = Json::object();
    for (const auto& [name, value] : metrics)
        metrics_obj[name] = value;
    j["metrics"] = metrics_obj;

    if (!defects_by_class.empty()) {
        Json by_class = Json::object();
        for (const auto& [name, count] : defects_by_class) {
            if (count < 0) invalid("defects_by_class['" + name + "'] must be non-negative");
            by_class[name] = count;
        }
        j["defects_by_class"] = by_class;
    }

    if (!radial_density.empty()) {
        Json density = Json::array();
        for (double v : radial_density) {
            if (v < 0.0) invalid("radial_density entries must be non-negative");
            density.push_back(v);
        }
        j["radial_density"] = density;
    }
    return j;
}

namespace {

bool is_sha256_hex(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) {
        const bool is_hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!is_hex) return false;
    }
    return true;
}

}  // namespace

Json EncryptedAnalyticsRequestPayload::to_json() const {
    if (request_id.empty()) invalid("encrypted analytics request needs a request_id");
    if (!one_of(scheme.backend, {"openfhe_cpu", "gpu_resident_library", "reference_cpu"})) {
        invalid("scheme.backend '" + scheme.backend + "' is not one of the schema's enum values");
    }
    if (metric_names.empty()) invalid("encrypted analytics request needs at least one metric name");
    if (slot_count < 1) invalid("slot_count must be >= 1");
    if (!one_of(ciphertext.encoding, {"raw_file", "base64"})) {
        invalid("ciphertext.encoding '" + ciphertext.encoding +
                "' is not one of the schema's enum values");
    }
    if (ciphertext.encoding == "raw_file" && ciphertext.path.empty()) {
        invalid("ciphertext.encoding is raw_file but no path was given");
    }
    if (ciphertext.encoding == "base64" && ciphertext.data.empty()) {
        invalid("ciphertext.encoding is base64 but no data was given");
    }
    if (ciphertext.bytes_len < 1) invalid("ciphertext.bytes_len must be >= 1");
    if (!is_sha256_hex(ciphertext.digest_sha256)) {
        invalid("ciphertext.digest_sha256 must be 64 lowercase hex characters");
    }

    Json j = Json::object();
    j["request_id"] = request_id;

    Json scheme_obj = Json::object();
    scheme_obj["name"] = "CKKS";
    scheme_obj["backend"] = scheme.backend;
    scheme_obj["ring_dimension"] = scheme.ring_dimension;
    scheme_obj["scaling_bits"] = scheme.scaling_bits;
    if (scheme.has_multiplicative_depth) {
        if (scheme.multiplicative_depth < 0)
            invalid("scheme.multiplicative_depth must be non-negative");
        scheme_obj["multiplicative_depth"] = scheme.multiplicative_depth;
    }
    j["scheme"] = scheme_obj;

    Json names = Json::array();
    for (const auto& name : metric_names)
        names.push_back(name);
    j["metric_names"] = names;
    j["slot_count"] = slot_count;

    Json ct = Json::object();
    ct["encoding"] = ciphertext.encoding;
    if (!ciphertext.path.empty()) ct["path"] = ciphertext.path;
    if (!ciphertext.data.empty()) ct["data"] = ciphertext.data;
    ct["bytes_len"] = ciphertext.bytes_len;
    ct["digest_sha256"] = ciphertext.digest_sha256;
    j["ciphertext"] = ct;

    if (has_weight) j["weight"] = weight;
    return j;
}

}  // namespace fabsim

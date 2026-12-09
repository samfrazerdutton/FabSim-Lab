#include "fabtwin/tool.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "fabsim/logging.hpp"

namespace fabtwin {
namespace {

constexpr const char* kComponent = "fabtwin.tool";

// Wafer ids must match the schema identifier pattern, so they are uppercase
// and dash-free: W0001 .. W9999 inside a lot.
std::string make_wafer_id(const std::string& lot_id, int slot) {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%s-W%02d", lot_id.c_str(), slot);
    return buf;
}

}  // namespace

// ---------------------------------------------------------------------------
// ToolConfig
// ---------------------------------------------------------------------------

const Recipe* ToolConfig::find_recipe(const std::string& id) const {
    for (const auto& r : recipes) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

ToolConfig ToolConfig::from_config(const fabsim::Config& cfg) {
    ToolConfig t;
    t.facility_id = cfg.string("facility_id", t.facility_id);
    t.tool_id = cfg.string("tool_id", t.tool_id);
    t.seed = static_cast<std::uint64_t>(cfg.integer("run.seed", static_cast<std::int64_t>(t.seed)));
    t.dt_s = cfg.number("run.dt_s", t.dt_s);
    t.telemetry_interval_s = cfg.number("run.telemetry_interval_s", t.telemetry_interval_s);
    t.max_sim_time_s = cfg.number("run.max_sim_time_s", t.max_sim_time_s);
    t.lot_size = static_cast<int>(cfg.integer("lot.size", t.lot_size));
    t.lot_id = cfg.string("lot.id", t.lot_id);
    t.recipe_id = cfg.require_string("lot.recipe_id");

    if (!fabsim::is_valid_identifier(t.facility_id)) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): facility_id '" + t.facility_id +
                                  "' must match the schema identifier pattern");
    }
    if (!fabsim::is_valid_identifier(t.lot_id)) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): lot.id '" + t.lot_id +
                                  "' must match the schema identifier pattern");
    }
    if (t.lot_size < 1 || t.lot_size > 25) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): lot.size must be 1..25 for a 300 mm FOUP");
    }
    if (!(t.dt_s > 0.0) || t.dt_s > 1.0) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): run.dt_s must be in (0, 1]");
    }
    if (t.dt_s > 0.2) {
        // The fastest modelled time constant is the MFC lag at 0.15 s. A step
        // above that stops resolving actuator dynamics; the run still works
        // but its numbers are not comparable to a 0.05 s run.
        LOG_WARN(kComponent,
                 "run.dt_s is coarser than the fastest modelled time constant (0.15 s MFC lag); "
                 "actuator dynamics will be under-resolved and results are not comparable to a "
                 "finer step",
                 fabsim::field("dt_s", t.dt_s));
    }
    if (t.telemetry_interval_s < t.dt_s) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): run.telemetry_interval_s must be at least run.dt_s");
    }

    // --- recipes ---------------------------------------------------------
    if (!cfg.has("recipes")) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): a 'recipes' object is required");
    }
    for (const auto& id : cfg.keys("recipes")) {
        fabsim::Config rc = cfg.section("recipes." + id);
        // The recipe id comes from the key, so the file cannot disagree with
        // itself about what a recipe is called.
        if (!rc.has("id")) rc.set("id", id);
        if (rc.require_string("id") != id) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): recipe key '" + id +
                                      "' disagrees with its id field '" + rc.require_string("id") +
                                      "'");
        }
        t.recipes.push_back(Recipe::from_config(rc));
    }
    if (!t.find_recipe(t.recipe_id)) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): lot.recipe_id '" + t.recipe_id +
                                  "' names no configured recipe");
    }

    // --- chambers --------------------------------------------------------
    if (!cfg.has("chambers")) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): a 'chambers' object is required");
    }
    for (const auto& id : cfg.keys("chambers")) {
        t.chambers.push_back(
            ChamberConfig::from_config(cfg.section("chambers." + id), id));
    }
    if (t.chambers.empty()) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): at least one chamber is required");
    }

    // --- load locks ------------------------------------------------------
    if (cfg.has("loadlocks")) {
        for (const auto& id : cfg.keys("loadlocks")) {
            fabsim::Config lc = cfg.section("loadlocks." + id);
            LoadlockConfig l;
            l.equipment_id = id;
            l.volume_m3 = lc.number("volume_m3", l.volume_m3);
            l.rough_speed_m3_s = lc.number("rough_speed_m3_s", l.rough_speed_m3_s);
            l.vent_conductance_m3_s = lc.number("vent_conductance_m3_s", l.vent_conductance_m3_s);
            l.vacuum_threshold_pa = lc.number("vacuum_threshold_pa", l.vacuum_threshold_pa);
            l.door_cycle_s = lc.number("door_cycle_s", l.door_cycle_s);
            t.loadlocks.push_back(l);
        }
    }
    if (t.loadlocks.empty()) {
        // A tool with no configured load lock gets one, because a cluster tool
        // without one cannot move a wafer into vacuum at all.
        t.loadlocks.push_back(LoadlockConfig{});
    }

    // --- robot -----------------------------------------------------------
    if (cfg.has("robot")) {
        fabsim::Config rc = cfg.section("robot");
        t.robot.equipment_id = rc.string("equipment_id", t.robot.equipment_id);
        t.robot.base_move_s = rc.number("base_move_s", t.robot.base_move_s);
        t.robot.align_s = rc.number("align_s", t.robot.align_s);
        t.robot.move_time_jitter_rel =
            rc.number("move_time_jitter_rel", t.robot.move_time_jitter_rel);
    }

    // Equipment identifiers must be unique: the whole event stream is routed
    // by them, so a duplicate would silently merge two machines.
    std::vector<std::string> ids;
    for (const auto& c : t.chambers) ids.push_back(c.equipment_id);
    for (const auto& l : t.loadlocks) ids.push_back(l.equipment_id);
    ids.push_back(t.robot.equipment_id);
    std::vector<std::string> sorted = ids;
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t i = 1; i < sorted.size(); ++i) {
        if (sorted[i] == sorted[i - 1]) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): duplicate equipment id '" +
                                      sorted[i] + "'");
        }
    }
    return t;
}

// ---------------------------------------------------------------------------
// RunSummary
// ---------------------------------------------------------------------------

fabsim::Json RunSummary::to_json() const {
    fabsim::Json j = fabsim::Json::object();
    j["sim_time_s"] = sim_time_s;
    j["wafers_started"] = wafers_started;
    j["wafers_completed"] = wafers_completed;
    j["wafers_aborted"] = wafers_aborted;
    j["wafers_within_spec"] = wafers_within_spec;
    j["events_published"] = events_published;
    j["robot_moves"] = robot_moves;
    j["robot_utilization"] = robot_utilization;
    j["throughput_wafers_per_hour"] = throughput_wph;
    fabsim::Json util = fabsim::Json::object();
    for (const auto& kv : chamber_utilization) util[kv.first] = kv.second;
    j["chamber_utilization"] = util;
    j["fault_manifest"] = fault_manifest;
    return j;
}

// ---------------------------------------------------------------------------
// ClusterTool
// ---------------------------------------------------------------------------

ClusterTool::ClusterTool(ToolConfig cfg, fabsim::EventBus& bus)
    : cfg_(std::move(cfg)),
      bus_(bus),
      publisher_(bus, "fabtwin", cfg_.facility_id, cfg_.seed),
      rng_(cfg_.seed) {
    recipe_ = cfg_.find_recipe(cfg_.recipe_id);
    if (!recipe_) {
        throw std::invalid_argument("fabtwin/tool: recipe '" + cfg_.recipe_id + "' not found");
    }

    for (const auto& cc : cfg_.chambers) {
        chambers_.push_back(std::make_unique<Chamber>(cc, rng_));
    }
    for (const auto& lc : cfg_.loadlocks) {
        loadlocks_.push_back(std::make_unique<Loadlock>(lc, rng_));
    }
    robot_ = std::make_unique<Robot>(cfg_.robot, rng_);

    wafers_.reserve(static_cast<std::size_t>(cfg_.lot_size));
    for (int slot = 1; slot <= cfg_.lot_size; ++slot) {
        Wafer w;
        w.wafer_id = make_wafer_id(cfg_.lot_id, slot);
        w.lot_id = cfg_.lot_id;
        w.slot = slot;
        w.stage = fabsim::WaferStage::Queued;
        w.location = "CARRIER";
        if (!fabsim::is_valid_identifier(w.wafer_id)) {
            throw std::invalid_argument("fabtwin/tool: generated wafer id '" + w.wafer_id +
                                        "' is not a valid schema identifier; shorten lot.id");
        }
        wafers_.push_back(std::move(w));
        queue_.push_back(static_cast<std::size_t>(slot - 1));
    }
}

Chamber* ClusterTool::chamber_by_id(const std::string& id) {
    for (auto& c : chambers_) {
        if (c->equipment_id() == id) return c.get();
    }
    return nullptr;
}

Loadlock* ClusterTool::loadlock_by_id(const std::string& id) {
    for (auto& l : loadlocks_) {
        if (l->equipment_id() == id) return l.get();
    }
    return nullptr;
}

double ClusterTool::robot_slowdown() const {
    return faults_.applied(FaultKind::RobotSlowdown, cfg_.robot.equipment_id, sim_time_s_);
}

void ClusterTool::publish_wafer_event(const Wafer& w, fabsim::WaferStage stage, double duration_s,
                                      const ProcessOutcome* outcome,
                                      const std::string& abort_reason) {
    fabsim::WaferEventPayload p;
    p.wafer_id = w.wafer_id;
    p.lot_id = w.lot_id;
    p.slot = w.slot;
    p.stage = stage;
    p.recipe_id = cfg_.recipe_id;
    if (duration_s >= 0.0) {
        p.has_duration = true;
        p.duration_s = duration_s;
    }
    if (outcome && stage == fabsim::WaferStage::RecipeComplete) {
        p.result.present = true;
        if (chamber_by_id(w.assigned_chamber) &&
            chamber_by_id(w.assigned_chamber)->module_type() == fabsim::ModuleType::Deposition) {
            p.result.has_film_thickness = true;
            p.result.film_thickness_nm = outcome->mean_thickness_nm;
        } else {
            p.result.has_etch_depth = true;
            p.result.etch_depth_nm = outcome->mean_thickness_nm;
        }
        p.result.uniformity_pct = outcome->nonuniformity_pct;
        p.result.mean_deviation_pct = outcome->mean_deviation_pct;
        p.result.within_spec = outcome->within_spec;
    }
    if (!abort_reason.empty()) p.abort_reason = abort_reason;

    const std::string& equipment = w.assigned_chamber.empty()
                                       ? (w.assigned_loadlock.empty() ? cfg_.tool_id
                                                                      : w.assigned_loadlock)
                                       : w.assigned_chamber;
    publisher_.publish(fabsim::EventType::WaferProcessEvent, sim_time_s_, equipment, p.to_json());
}

void ClusterTool::advance_stage(Wafer& w, fabsim::WaferStage stage) {
    const double duration = sim_time_s_ - w.stage_entered_s;
    w.stage = stage;
    w.stage_entered_s = sim_time_s_;
    const ProcessOutcome* outcome =
        (stage == fabsim::WaferStage::RecipeComplete) ? &w.outcome : nullptr;
    publish_wafer_event(w, stage, duration, outcome,
                        stage == fabsim::WaferStage::Aborted ? w.outcome.abort_reason : "");
}

void ClusterTool::publish_telemetry() {
    for (auto& c : chambers_) {
        publisher_.publish(fabsim::EventType::EquipmentTelemetry, sim_time_s_, c->equipment_id(),
                           c->telemetry(sim_time_s_).to_json());
    }
    for (auto& l : loadlocks_) {
        publisher_.publish(fabsim::EventType::EquipmentTelemetry, sim_time_s_, l->equipment_id(),
                           l->telemetry(sim_time_s_).to_json());
    }
    publisher_.publish(fabsim::EventType::EquipmentTelemetry, sim_time_s_,
                       robot_->equipment_id(), robot_->telemetry(sim_time_s_).to_json());
    last_telemetry_s_ = sim_time_s_;
}

double ClusterTool::initialize() {
    if (initialized_) return 0.0;
    const double start = sim_time_s_;

    for (auto& c : chambers_) c->request_pumpdown();
    LOG_INFO(kComponent, "initializing tool", fabsim::field("tool", cfg_.tool_id),
             fabsim::field("chambers", chambers_.size()),
             fabsim::field("loadlocks", loadlocks_.size()),
             fabsim::field("recipe", cfg_.recipe_id), fabsim::field("lot_size", cfg_.lot_size));

    // Pump every chamber to base before admitting the first wafer. Bounded so
    // a misconfigured vacuum system fails loudly instead of hanging.
    const double limit_s = 600.0;
    while (sim_time_s_ - start < limit_s) {
        bool all_at_base = true;
        for (auto& c : chambers_) {
            c->step(cfg_.dt_s, sim_time_s_, faults_);
            if (c->phase() != ChamberPhase::AtBasePressure) all_at_base = false;
        }
        for (auto& l : loadlocks_) l->step(cfg_.dt_s, 0.0);
        robot_->step(cfg_.dt_s);
        sim_time_s_ += cfg_.dt_s;
        if (sim_time_s_ - last_telemetry_s_ >= cfg_.telemetry_interval_s) publish_telemetry();
        if (all_at_base) break;
    }

    for (auto& c : chambers_) {
        if (c->phase() != ChamberPhase::AtBasePressure) {
            throw std::runtime_error("fabtwin/tool: chamber " + c->equipment_id() +
                                     " did not reach base pressure within " +
                                     std::to_string(limit_s) + " simulated seconds (reached " +
                                     std::to_string(c->true_pressure_pa()) + " Pa)");
        }
    }
    initialized_ = true;
    const double elapsed = sim_time_s_ - start;
    LOG_INFO(kComponent, "tool initialized", fabsim::field("pumpdown_s", elapsed));
    return elapsed;
}

void ClusterTool::service_loadlocks() {
    for (auto& l : loadlocks_) {
        // A load lock at atmosphere holding a processed wafer releases it to
        // the carrier and the wafer is done.
        if (l->state() == LoadlockState::AtAtmosphere && l->occupied()) {
            const std::string wafer_id = l->occupant();
            auto it = std::find_if(wafers_.begin(), wafers_.end(),
                                   [&](const Wafer& w) { return w.wafer_id == wafer_id; });
            if (it == wafers_.end()) {
                throw std::logic_error("fabtwin/tool: load lock " + l->equipment_id() +
                                       " holds unknown wafer " + wafer_id);
            }
            if (it->stage == fabsim::WaferStage::ChamberVent) {
                l->release_to_atmosphere();
                it->location = "CARRIER";
                advance_stage(*it, fabsim::WaferStage::LoadlockExit);
                advance_stage(*it, fabsim::WaferStage::InspectionQueued);
                if (inspection_hook_) inspection_hook_(*it);
                advance_stage(*it, fabsim::WaferStage::Complete);
                it->finished = true;
                ++wafers_completed_;
                if (it->outcome.within_spec) ++wafers_within_spec_;
            } else if (it->stage == fabsim::WaferStage::Queued ||
                       it->stage == fabsim::WaferStage::LoadlockEnter) {
                // A fresh wafer that has not started pumping yet: nothing to do
                // here, load_wafer already queued the pump-down.
            }
            continue;
        }

        // An empty load lock at atmosphere takes the next queued wafer.
        if (l->state() == LoadlockState::AtAtmosphere && !l->occupied() && !queue_.empty()) {
            const std::size_t idx = queue_.front();
            queue_.pop_front();
            Wafer& w = wafers_[idx];
            w.assigned_loadlock = l->equipment_id();
            w.location = l->equipment_id();
            l->load_wafer(w.wafer_id);
            advance_stage(w, fabsim::WaferStage::LoadlockEnter);
            advance_stage(w, fabsim::WaferStage::ChamberPumpdown);
        }
    }
}

void ClusterTool::schedule_transport() {
    if (!robot_->idle() || move_in_flight_) return;

    // Priority 1: get finished wafers out of chambers, because a chamber
    // holding a finished wafer is a blocked resource.
    for (auto& c : chambers_) {
        if (!c->recipe_finished() || c->current_wafer_id().empty()) continue;
        const std::string wafer_id = c->current_wafer_id();
        auto it = std::find_if(wafers_.begin(), wafers_.end(),
                               [&](const Wafer& w) { return w.wafer_id == wafer_id; });
        if (it == wafers_.end()) continue;
        if (it->stage != fabsim::WaferStage::RecipeComplete &&
            it->stage != fabsim::WaferStage::Aborted) {
            continue;
        }
        // It needs a load lock that is at vacuum and empty.
        for (auto& l : loadlocks_) {
            if (l->state() != LoadlockState::AtVacuum || l->occupied()) continue;
            pending_move_ = PendingMove{MoveKind::ChamberToLoadlock,
                                        static_cast<std::size_t>(it - wafers_.begin()),
                                        l->equipment_id(), c->equipment_id()};
            robot_->begin_move(c->equipment_id(), l->equipment_id(), robot_slowdown());
            move_in_flight_ = true;
            advance_stage(*it, fabsim::WaferStage::RobotTransferOut);
            return;
        }
    }

    // Priority 2: feed an idle chamber from a load lock that is at vacuum.
    for (auto& l : loadlocks_) {
        if (l->state() != LoadlockState::AtVacuum || !l->occupied()) continue;
        const std::string wafer_id = l->occupant();
        auto it = std::find_if(wafers_.begin(), wafers_.end(),
                               [&](const Wafer& w) { return w.wafer_id == wafer_id; });
        if (it == wafers_.end() || it->stage != fabsim::WaferStage::ChamberPumpdown) continue;

        for (auto& c : chambers_) {
            if (c->phase() != ChamberPhase::AtBasePressure) continue;
            // A non-empty wafer id means the module still holds a wafer,
            // whether it is mid-recipe or awaiting unload. Either way it
            // cannot take new work.
            if (!c->current_wafer_id().empty()) continue;
            pending_move_ = PendingMove{MoveKind::LoadlockToChamber,
                                        static_cast<std::size_t>(it - wafers_.begin()),
                                        l->equipment_id(), c->equipment_id()};
            robot_->begin_move(l->equipment_id(), c->equipment_id(), robot_slowdown());
            move_in_flight_ = true;
            it->assigned_chamber = c->equipment_id();
            advance_stage(*it, fabsim::WaferStage::RobotTransferIn);
            return;
        }
    }
}

void ClusterTool::complete_move() {
    move_in_flight_ = false;
    Wafer& w = wafers_[pending_move_.wafer_index];
    Loadlock* lock = loadlock_by_id(pending_move_.loadlock_id);
    Chamber* chamber = chamber_by_id(pending_move_.chamber_id);
    if (!lock || !chamber) {
        throw std::logic_error("fabtwin/tool: completed a move referencing unknown equipment");
    }

    if (pending_move_.kind == MoveKind::LoadlockToChamber) {
        lock->release_to_vacuum();
        w.location = chamber->equipment_id();
        chamber->start_recipe(*recipe_, w.wafer_id);
        advance_stage(w, fabsim::WaferStage::RecipeStabilize);
    } else {
        lock->accept_from_vacuum(w.wafer_id);
        // The chamber is only free once the wafer has physically left it.
        // Without this the module keeps reporting an occupant and the
        // scheduler never dispatches to it again, which stalls the lot after
        // the first wafer.
        chamber->release_wafer();
        w.location = lock->equipment_id();
        w.assigned_loadlock = lock->equipment_id();
        advance_stage(w, fabsim::WaferStage::ChamberVent);
    }
}

void ClusterTool::service_chambers() {
    for (auto& c : chambers_) {
        if (c->current_wafer_id().empty()) continue;
        const std::string wafer_id = c->current_wafer_id();
        auto it = std::find_if(wafers_.begin(), wafers_.end(),
                               [&](const Wafer& w) { return w.wafer_id == wafer_id; });
        if (it == wafers_.end()) continue;

        // Stabilize -> processing is a chamber-internal transition; mirror it
        // into the wafer stage so the event stream shows it.
        if (it->stage == fabsim::WaferStage::RecipeStabilize &&
            c->phase() == ChamberPhase::Processing) {
            advance_stage(*it, fabsim::WaferStage::Processing);
        }

        if (c->recipe_finished() && it->stage != fabsim::WaferStage::RecipeComplete &&
            it->stage != fabsim::WaferStage::Aborted &&
            it->stage != fabsim::WaferStage::RobotTransferOut &&
            it->stage != fabsim::WaferStage::ChamberVent &&
            it->stage != fabsim::WaferStage::LoadlockExit &&
            it->stage != fabsim::WaferStage::InspectionQueued &&
            it->stage != fabsim::WaferStage::Complete) {
            it->outcome = c->outcome();
            if (c->outcome().completed) {
                advance_stage(*it, fabsim::WaferStage::RecipeComplete);
            } else {
                advance_stage(*it, fabsim::WaferStage::Aborted);
                ++wafers_aborted_;
            }
        }
    }
}

void ClusterTool::step_once() {
    if (!initialized_) initialize();

    // Fixed advance order. This ordering is part of the determinism contract:
    // plant first, then transport, then scheduling, so a decision is always
    // made against the state at the end of the step.
    for (auto& c : chambers_) c->step(cfg_.dt_s, sim_time_s_, faults_);
    for (auto& l : loadlocks_) {
        l->step(cfg_.dt_s, faults_.applied(FaultKind::ChamberLeak, l->equipment_id(), sim_time_s_));
    }
    const bool move_done = robot_->step(cfg_.dt_s);

    sim_time_s_ += cfg_.dt_s;

    if (move_done && move_in_flight_) complete_move();
    service_chambers();
    service_loadlocks();
    schedule_transport();

    if (sim_time_s_ - last_telemetry_s_ >= cfg_.telemetry_interval_s - 1e-12) publish_telemetry();
}

bool ClusterTool::lot_finished() const {
    if (!queue_.empty()) return false;
    for (const auto& w : wafers_) {
        if (!w.finished && w.stage != fabsim::WaferStage::Aborted) return false;
    }
    return true;
}

RunSummary ClusterTool::run() {
    initialize();
    const double deadline = cfg_.max_sim_time_s;
    while (sim_time_s_ < deadline && !lot_finished()) {
        step_once();
    }
    if (!lot_finished()) {
        LOG_WARN(kComponent, "run hit max_sim_time_s before the lot finished",
                 fabsim::field("sim_time_s", sim_time_s_),
                 fabsim::field("completed", wafers_completed_),
                 fabsim::field("lot_size", cfg_.lot_size));
    }
    bus_.flush();
    return summary();
}

RunSummary ClusterTool::summary() const {
    RunSummary s;
    s.sim_time_s = sim_time_s_;
    s.wafers_started = static_cast<std::int64_t>(wafers_.size()) -
                       static_cast<std::int64_t>(queue_.size());
    s.wafers_completed = wafers_completed_;
    s.wafers_aborted = wafers_aborted_;
    s.wafers_within_spec = wafers_within_spec_;
    s.events_published = bus_.published();
    s.robot_moves = robot_->moves_completed();
    s.robot_utilization = robot_->utilization();
    s.throughput_wph = sim_time_s_ > 0.0
                           ? static_cast<double>(wafers_completed_) * 3600.0 / sim_time_s_
                           : 0.0;
    for (const auto& c : chambers_) {
        s.chamber_utilization.emplace_back(c->equipment_id(), c->utilization());
    }
    s.fault_manifest = faults_.manifest();
    return s;
}

}  // namespace fabtwin

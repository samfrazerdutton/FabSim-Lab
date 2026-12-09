#include "fabcontrol/controller.hpp"

#include <stdexcept>

#include "fabsim/logging.hpp"

namespace fabcontrol {
namespace {

constexpr const char* kComponent = "fabcontrol.controller";

// Each EquipmentController owns its own Publisher (one per piece of
// equipment, in a real deployment), so its sequence counter is legitimately
// independent of every other controller's -- the schema's producer field
// has to say so for an external consumer to tell the streams apart, which
// means it has to be unique per equipment, not just "fabcontrol" for all of
// them. equipment_id's own charset (uppercase, digits, '-', '_') is not the
// producer field's (lowercase, digits, '_'), hence the translation rather
// than reusing it directly.
std::string producer_name_for(const std::string& equipment_id) {
    std::string out = "fabcontrol_";
    for (char c : equipment_id) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    return out;
}

}  // namespace

ControllerConfig ControllerConfig::from_config(const fabsim::Config& cfg,
                                               const std::string& equipment_id) {
    ControllerConfig c;
    c.equipment_id = equipment_id;
    c.facility_id = cfg.string("facility_id", c.facility_id);
    c.initialization_s = cfg.number("initialization_s", c.initialization_s);
    c.max_initialization_wait_s =
        cfg.number("max_initialization_wait_s", c.max_initialization_wait_s);
    c.recovery_s = cfg.number("recovery_s", c.recovery_s);
    c.telemetry_interval_s = cfg.number("telemetry_interval_s", c.telemetry_interval_s);
    if (cfg.has("interlocks")) {
        c.interlocks = InterlockConfig::from_config(cfg.section("interlocks"));
    }
    if (!(c.initialization_s > 0.0) || !(c.recovery_s > 0.0) ||
        !(c.max_initialization_wait_s > 0.0) || !(c.telemetry_interval_s > 0.0)) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): initialization_s, max_initialization_wait_s, recovery_s and "
                                  "telemetry_interval_s must be positive");
    }
    if (c.max_initialization_wait_s < c.initialization_s) {
        throw fabsim::ConfigError(
            "config (" + cfg.origin() +
            "): max_initialization_wait_s must be at least initialization_s, or "
            "initialization could never succeed before the watchdog fires");
    }
    return c;
}

EquipmentController::EquipmentController(ControllerConfig cfg, fabtwin::Chamber& chamber,
                                         fabsim::EventBus& bus, std::uint64_t run_seed)
      : cfg_(std::move(cfg)),
        chamber_(chamber),
        publisher_(bus, producer_name_for(cfg_.equipment_id), cfg_.facility_id, run_seed) {
    if (!fabsim::is_valid_identifier(cfg_.equipment_id)) {
        throw std::invalid_argument("fabcontrol: equipment_id '" + cfg_.equipment_id +
                                    "' is not a valid schema identifier");
    }
    // The controller's equipment id must name the chamber it controls, or every
    // event it publishes would be attributed to the wrong machine.
    if (cfg_.equipment_id != chamber.equipment_id()) {
        throw std::invalid_argument("fabcontrol: controller equipment_id '" + cfg_.equipment_id +
                                    "' does not match the chamber it controls ('" +
                                    chamber.equipment_id() + "')");
    }
}

void EquipmentController::publish(const Transition& t, double sim_time_s) {
    publisher_.publish(fabsim::EventType::EquipmentStateChange, sim_time_s, cfg_.equipment_id,
                       t.to_payload());
    ++published_;
}

InterlockStatus EquipmentController::observe_now(double sim_time_s) {
    (void)sim_time_s;
    ControllerKnowledge known;
    known.initialization_complete = initialization_complete_;
    known.door_closed = door_closed_;
    known.emergency_stop_latched = (machine_.state() == EquipmentState::EmergencyStop);
    known.wafer_present = wafer_present_;
    last_observation_ = observe(chamber_, known);
    last_interlocks_ = evaluate_interlocks(last_observation_, cfg_.interlocks);
    return last_interlocks_;
}

void EquipmentController::load_wafer(const std::string& wafer_id) {
    // Identifier validity is checked unconditionally: a malformed id is wrong
    // regardless of what state the equipment happens to be in.
    if (!fabsim::is_valid_identifier(wafer_id)) {
        throw std::invalid_argument("fabcontrol: wafer id '" + wafer_id +
                                    "' is not a valid schema identifier");
    }
    if (wafer_present_) {
        throw std::logic_error("fabcontrol: cannot load '" + wafer_id + "' into " +
                               cfg_.equipment_id + ": it already holds '" + loaded_wafer_id_ +
                               "'; unload_wafer() first");
    }
    // A transfer robot has no business opening a chamber that is not under
    // vacuum and under supervised, healthy control -- OFFLINE (not even
    // pumped down), INITIALIZING (not yet proven healthy), FAULT, RECOVERY
    // and EMERGENCY_STOP all deny physical access. PROCESSING and PAUSED are
    // already structurally unreachable here: by the time either is entered,
    // wafer_present_ is already true (CmdStart requires it), so the check
    // above catches them. IDLE and READY are where a real cluster tool's
    // wafer transfer step actually happens -- at base pressure, controller
    // satisfied the equipment is healthy, no recipe yet running.
    if (machine_.state() != EquipmentState::Idle && machine_.state() != EquipmentState::Ready) {
        throw std::logic_error("fabcontrol: cannot load '" + wafer_id + "' into " +
                               cfg_.equipment_id + ": it is " +
                               fabsim::to_string(machine_.state()) +
                               ", not IDLE or READY -- no transfer robot has access here");
    }
    wafer_present_ = true;
    loaded_wafer_id_ = wafer_id;
    LOG_DEBUG(kComponent, "wafer loaded", fabsim::field("equipment", cfg_.equipment_id),
              fabsim::field("wafer", wafer_id));
}

void EquipmentController::unload_wafer() {
    if (!wafer_present_) {
        throw std::logic_error("fabcontrol: " + cfg_.equipment_id + " has no wafer to unload");
    }
    // A wafer cannot be physically pulled out of a sealed, pumped-down chamber
    // mid-recipe. This mirrors the real constraint rather than merely
    // bookkeeping it: PROCESSING and PAUSED are the states in which the
    // chamber is actively holding gas and plasma around the wafer.
    if (machine_.state() == EquipmentState::Processing ||
        machine_.state() == EquipmentState::Paused) {
        throw std::logic_error("fabcontrol: cannot unload a wafer from " + cfg_.equipment_id +
                               " while it is " + fabsim::to_string(machine_.state()));
    }
    LOG_DEBUG(kComponent, "wafer unloaded", fabsim::field("equipment", cfg_.equipment_id),
              fabsim::field("wafer", loaded_wafer_id_));
    wafer_present_ = false;
    loaded_wafer_id_.clear();
}

std::vector<std::string> EquipmentController::explain_last_interlocks() const {
    return explain_interlocks(last_observation_, cfg_.interlocks);
}

Transition EquipmentController::raise(Trigger condition, double sim_time_s) {
    if (is_command(condition)) {
        throw std::invalid_argument(std::string("fabcontrol: raise() is for equipment conditions, "
                                                "not commands; got ") +
                                    to_string(condition));
    }
    const Transition t = machine_.apply(condition, observe_now(sim_time_s), physical_reset_);
    // A condition that does not change the state is not published: it would
    // flood the stream with "still in spec" every step. Rejections ARE
    // published, because a condition the machine refused is informative.
    if (!t.accepted || !t.state_unchanged) publish(t, sim_time_s);
    return t;
}

CommandResult EquipmentController::submit(Trigger command, double sim_time_s) {
    if (!is_command(command)) {
        // A host asserting an equipment condition could talk its way into
        // PROCESSING, so this is a programming error rather than a refusal.
        throw std::invalid_argument(
            std::string("fabcontrol: submit() accepts commands only; '") + to_string(command) +
            "' is an equipment condition and may only be raised by the controller itself");
    }
    if (command == Trigger::CmdStart) {
        throw std::invalid_argument(
            "fabcontrol: use submit_start(recipe, wafer_id, t) to start a process; a bare start "
            "command carries no recipe");
    }

    CommandResult result;
    result.interlocks = observe_now(sim_time_s);
    result.transition = machine_.apply(command, result.interlocks, physical_reset_);

    if (!result.transition.accepted) {
        result.interlock_detail = explain_last_interlocks();
        LOG_WARN(kComponent, "command refused", fabsim::field("equipment", cfg_.equipment_id),
                 fabsim::field("command", to_string(command)),
                 fabsim::field("state", fabsim::to_string(machine_.state())),
                 fabsim::field("reason", to_string(result.transition.reason)));
    }
    publish(result.transition, sim_time_s);

    // --- equipment-side effects, only for an ACCEPTED transition ----------
    if (result.transition.accepted && !result.transition.state_unchanged) {
        switch (result.transition.to) {
            case EquipmentState::Initializing:
                initialization_complete_ = false;
                initializing_elapsed_s_ = 0.0;
                initializing_total_elapsed_s_ = 0.0;
                if (chamber_.phase() == fabtwin::ChamberPhase::AtAtmosphere) {
                    chamber_.request_pumpdown();
                }
                break;
            case EquipmentState::Idle:
                // Leaving PROCESSING or PAUSED for IDLE means the process is
                // over, by command or by completion.
                if (recipe_running_) {
                    chamber_.abort_recipe("stopped by command " + std::string(to_string(command)));
                    recipe_running_ = false;
                }
                break;
            case EquipmentState::Paused:
                // The chamber has no pause of its own: a plasma process cannot
                // be suspended and resumed without consequence, so pausing
                // aborts the recipe and the wafer is marked accordingly. This
                // is stated here rather than silently treated as a no-op.
                if (recipe_running_) {
                    chamber_.abort_recipe("paused by command; a plasma recipe cannot be suspended");
                    recipe_running_ = false;
                }
                break;
            case EquipmentState::Recovery: recovery_elapsed_s_ = 0.0; break;
            case EquipmentState::EmergencyStop:
                // A safe halt: everything stops now.
                if (recipe_running_) {
                    chamber_.abort_recipe("emergency stop");
                    recipe_running_ = false;
                }
                initialization_complete_ = false;
                LOG_ERROR(kComponent, "EMERGENCY STOP latched",
                          fabsim::field("equipment", cfg_.equipment_id),
                          fabsim::field("from", fabsim::to_string(result.transition.from)));
                break;
            case EquipmentState::Offline: initialization_complete_ = false; break;
            case EquipmentState::Processing:
                // Unreachable: Processing is only entered via submit_start().
                break;
            case EquipmentState::Ready:
            case EquipmentState::Fault: break;
        }
    }
    return result;
}

CommandResult EquipmentController::submit_start(const fabtwin::Recipe& recipe,
                                                const std::string& wafer_id, double sim_time_s) {
    // A MISMATCHED wafer id (a wafer is loaded, but it is not the one being
    // asked for) is a dispatch bug upstream -- a scheduler asking to process
    // the wrong wafer -- not something the interlock bitmask can express
    // (WaferPresent is boolean; it has no notion of identity), so it throws
    // rather than producing a misleading refusal.
    //
    // An EMPTY chamber is different: that is exactly what the WaferPresent
    // interlock exists to catch, so it is deliberately NOT special-cased here
    // and is left to flow through the normal interlock evaluation below,
    // producing an ordinary, auditable CommandResult refusal.
    if (wafer_present_ && loaded_wafer_id_ != wafer_id) {
        throw std::invalid_argument("fabcontrol: cannot start '" + wafer_id + "' on " +
                                    cfg_.equipment_id + ": the wafer physically loaded is '" +
                                    loaded_wafer_id_ + "'");
    }

    CommandResult result;
    result.interlocks = observe_now(sim_time_s);
    result.transition = machine_.apply(Trigger::CmdStart, result.interlocks, physical_reset_);

    if (!result.transition.accepted) {
        result.interlock_detail = explain_last_interlocks();
        LOG_WARN(kComponent, "start refused", fabsim::field("equipment", cfg_.equipment_id),
                 fabsim::field("state", fabsim::to_string(machine_.state())),
                 fabsim::field("reason", to_string(result.transition.reason)),
                 fabsim::field("recipe", recipe.id), fabsim::field("wafer", wafer_id));
    }
    publish(result.transition, sim_time_s);

    if (result.transition.accepted && !result.transition.state_unchanged) {
        // The accepted transition is what authorizes this. If the chamber then
        // refuses -- because its own phase is wrong -- that is a genuine
        // inconsistency between controller and equipment, so it faults rather
        // than being swallowed.
        try {
            chamber_.start_recipe(recipe, wafer_id);
            recipe_running_ = true;
            LOG_INFO(kComponent, "process started", fabsim::field("equipment", cfg_.equipment_id),
                     fabsim::field("recipe", recipe.id), fabsim::field("wafer", wafer_id));
        } catch (const std::exception& e) {
            LOG_ERROR(kComponent, "the chamber refused an authorized start",
                      fabsim::field("equipment", cfg_.equipment_id),
                      fabsim::field("error", e.what()));
            raise(Trigger::EvLimitViolated, sim_time_s);
            result.transition = machine_.history().back();
        }
    }
    return result;
}

void EquipmentController::step(double dt_s, double sim_time_s,
                               const fabtwin::FaultInjector& faults) {
    if (dt_s <= 0.0) throw std::invalid_argument("fabcontrol: dt_s must be positive");

    // The equipment advances regardless of what the controller thinks. Physics
    // does not wait for permission.
    chamber_.step(dt_s, sim_time_s, faults);

    // Publish the chamber's own equipment.telemetry on the same bus and with
    // the same equipment/facility identifiers as its equipment.state_change
    // events. This is what makes FabTwin and FabControl communicate through
    // the shared event architecture in a single run that does not go through
    // fabtwin::ClusterTool: without it, a consumer reading this controller's
    // output would see state transitions but never the pressure, temperature
    // or actuator signals the chamber is actually reporting.
    if (sim_time_s - last_telemetry_s_ >= cfg_.telemetry_interval_s - 1e-12) {
        publisher_.publish(fabsim::EventType::EquipmentTelemetry, sim_time_s, cfg_.equipment_id,
                           chamber_.telemetry(sim_time_s).to_json());
        last_telemetry_s_ = sim_time_s;
    }

    const InterlockStatus interlocks = observe_now(sim_time_s);

    switch (machine_.state()) {
        case EquipmentState::Initializing: {
            initializing_total_elapsed_s_ += dt_s;

            // A limit violation during initialization is an immediate
            // failure, whatever the two timers say.
            if (!interlocks.satisfied(Interlock::NoActiveLimitViolation)) {
                raise(Trigger::EvInitializeFailed, sim_time_s);
                break;
            }

            // Pump-down duration is physically variable (FabTwin's own
            // chamber tests observe roughly 10-400+ s depending on
            // configuration), so the self-test settling clock does not start
            // until the chamber has actually arrived at base pressure. Not
            // yet there is simply "still waiting", not a failure -- and the
            // settling timer resets if the chamber ever leaves base pressure
            // again before the self-test completes, so a brief excursion
            // cannot be averaged away.
            if (chamber_.phase() != fabtwin::ChamberPhase::AtBasePressure) {
                initializing_elapsed_s_ = 0.0;
            } else {
                initializing_elapsed_s_ += dt_s;
                if (initializing_elapsed_s_ >= cfg_.initialization_s) {
                    initialization_complete_ = true;
                    raise(Trigger::EvInitializeComplete, sim_time_s);
                    break;
                }
            }

            // The watchdog: a chamber that genuinely cannot reach base
            // pressure (a real equipment problem, e.g. a severe leak) must
            // not wait forever.
            if (initializing_total_elapsed_s_ >= cfg_.max_initialization_wait_s) {
                raise(Trigger::EvInitializeFailed, sim_time_s);
            }
            break;
        }

        case EquipmentState::Idle: {
            if (!interlocks.satisfied(Interlock::NoActiveLimitViolation)) {
                raise(Trigger::EvLimitViolated, sim_time_s);
                break;
            }
            // Conditions coming into spec is what promotes IDLE to READY. The
            // transition is itself interlock-guarded, so asserting the
            // condition is not enough on its own.
            if (interlocks.satisfied(Interlock::PressureWithinWindow) &&
                interlocks.satisfied(Interlock::TemperatureWithinWindow)) {
                raise(Trigger::EvConditionsInSpec, sim_time_s);
            }
            break;
        }

        case EquipmentState::Ready: {
            if (!interlocks.satisfied(Interlock::NoActiveLimitViolation)) {
                raise(Trigger::EvLimitViolated, sim_time_s);
                break;
            }
            if (!interlocks.satisfied(Interlock::PressureWithinWindow) ||
                !interlocks.satisfied(Interlock::TemperatureWithinWindow)) {
                raise(Trigger::EvConditionsOutOfSpec, sim_time_s);
            }
            break;
        }

        case EquipmentState::Processing: {
            if (!interlocks.satisfied(Interlock::NoActiveLimitViolation)) {
                raise(Trigger::EvLimitViolated, sim_time_s);
                recipe_running_ = false;
                break;
            }
            if (recipe_running_ && chamber_.recipe_finished()) {
                recipe_running_ = false;
                if (chamber_.outcome().completed) {
                    raise(Trigger::EvRecipeComplete, sim_time_s);
                } else {
                    // The chamber aborted on its own -- an envelope limit, most
                    // likely. That is a fault, not a normal completion.
                    raise(Trigger::EvLimitViolated, sim_time_s);
                }
            }
            break;
        }

        case EquipmentState::Paused: {
            if (!interlocks.satisfied(Interlock::NoActiveLimitViolation)) {
                raise(Trigger::EvLimitViolated, sim_time_s);
            }
            break;
        }

        case EquipmentState::Recovery: {
            recovery_elapsed_s_ += dt_s;
            if (recovery_elapsed_s_ < cfg_.recovery_s) break;
            // Recovery completes only if conditions have actually been
            // revalidated. The transition is guarded as well, so a recovery
            // that reports success while something is still violated is
            // refused by the state machine rather than trusted here.
            if (interlocks.satisfied(Interlock::NoActiveLimitViolation) &&
                interlocks.satisfied(Interlock::DoorClosed)) {
                raise(Trigger::EvRecoveryValidated, sim_time_s);
            } else {
                raise(Trigger::EvRecoveryFailed, sim_time_s);
                recovery_elapsed_s_ = 0.0;
            }
            break;
        }

        case EquipmentState::Offline:
        case EquipmentState::Fault:
        case EquipmentState::EmergencyStop:
            // Nothing is driven from these states. Leaving them requires a
            // command, which is the operator's decision rather than the
            // controller's.
            break;
    }
}

fabsim::Json EquipmentController::summary() const {
    fabsim::Json j = fabsim::Json::object();
    j["equipment_id"] = cfg_.equipment_id;
    j["state"] = fabsim::to_string(machine_.state());
    j["commands_accepted"] = machine_.accepted_count();
    j["commands_rejected"] = machine_.rejected_count();
    j["emergency_stops"] = machine_.emergency_stop_count();
    j["state_changes_published"] = published_;
    j["initialization_complete"] = initialization_complete_;
    j["interlock_mask"] = static_cast<std::int64_t>(last_interlocks_.mask());
    fabsim::Json violated = fabsim::Json::array();
    for (const auto& name : last_interlocks_.violated_names())
        violated.push_back(name);
    j["interlocks_violated"] = violated;
    return j;
}

}  // namespace fabcontrol

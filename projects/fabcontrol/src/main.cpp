// fabcontrol_demo -- drive a simulated chamber through the control system.
//
//     fabcontrol_demo [--out events.ndjson] [--log-level warn]
//
// Runs a scripted scenario that exercises the parts of an equipment controller
// that matter: a refused command, the nominal initialization sequence, a start
// refused for a missing interlock, a successful process, a fault, a recovery
// that fails and then succeeds, and an emergency stop that software cannot
// clear.
//
// EDUCATIONAL SIMULATOR. Nothing here connects to real manufacturing
// equipment, and nothing here may be used to bypass a real industrial safety
// system.

#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "fabcontrol/controller.hpp"
#include "fabsim/event_bus.hpp"
#include "fabsim/logging.hpp"

namespace {

struct Scenario {
    fabtwin::ChamberConfig chamber_cfg;
    std::unique_ptr<fabtwin::Chamber> chamber;
    std::unique_ptr<fabcontrol::EquipmentController> controller;
    fabtwin::FaultInjector faults;
    fabtwin::Recipe recipe;
    double t = 0.0;
    int step_number = 0;

    Scenario(fabsim::EventBus& bus, const fabtwin::ChamberConfig& cc,
             const fabcontrol::ControllerConfig& ctrl)
          : chamber_cfg(cc) {
        fabsim::Rng rng(20261209);
        chamber = std::make_unique<fabtwin::Chamber>(chamber_cfg, rng);
        controller =
            std::make_unique<fabcontrol::EquipmentController>(ctrl, *chamber, bus, 20261209);

        recipe.id = "demo_etch";
        recipe.target_thickness_nm = 100.0;
        recipe.spec_thickness_tolerance_pct = 20.0;
        recipe.spec_nonuniformity_pct = 5.0;
        fabtwin::RecipeStep s;
        s.name = "main_etch";
        s.duration_s = 12.0;
        s.max_stabilize_s = 30.0;
        recipe.steps.push_back(s);
    }

    void banner(const std::string& title) {
        ++step_number;
        std::printf("\n%2d. %s\n", step_number, title.c_str());
        std::printf("    ");
        for (std::size_t i = 0; i < 68; ++i)
            std::printf("-");
        std::printf("\n");
    }

    void show_state() const {
        std::printf("    state: %-14s  t = %7.2f s  chamber: %s\n",
                    fabsim::to_string(controller->state()), t,
                    fabtwin::to_string(chamber->phase()));
    }

    void show(const fabcontrol::CommandResult& r) {
        std::printf("    %s  %-26s %s -> %s\n", r.accepted() ? "ACCEPTED" : "REFUSED ",
                    fabcontrol::to_string(r.transition.trigger),
                    fabsim::to_string(r.transition.from), fabsim::to_string(r.state()));
        if (!r.accepted()) {
            std::printf("              reason: %s\n", fabcontrol::to_string(r.transition.reason));
            for (const auto& name : r.transition.interlocks_violated) {
                std::printf("              blocked by: %s\n", name.c_str());
            }
            // The measured evidence, which is what makes a refusal diagnosable.
            for (const auto& line : r.interlock_detail) {
                std::printf("              %s\n", line.c_str());
            }
        }
    }

    void advance(double seconds) {
        const int steps = static_cast<int>(seconds / 0.05);
        for (int i = 0; i < steps; ++i) {
            controller->step(0.05, t, faults);
            t += 0.05;
        }
    }

    bool advance_until(fabsim::EquipmentState target, double budget_s) {
        const int steps = static_cast<int>(budget_s / 0.05);
        for (int i = 0; i < steps; ++i) {
            if (controller->state() == target) return true;
            controller->step(0.05, t, faults);
            t += 0.05;
        }
        return controller->state() == target;
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::string out_path;
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") {
                std::puts("fabcontrol_demo [--out events.ndjson] [--log-level <level>]");
                std::puts("");
                std::puts("Drives a simulated chamber through the FabControl state machine,");
                std::puts("including refused commands, a fault, a failed recovery, and an");
                std::puts("emergency stop that software alone cannot clear.");
                std::puts("");
                std::puts("EDUCATIONAL SIMULATOR: this controls nothing real.");
                return 0;
            }
            if (arg == "--out") {
                if (i + 1 >= argc) throw std::runtime_error("--out needs a path");
                out_path = argv[++i];
            } else if (arg == "--log-level") {
                if (i + 1 >= argc) throw std::runtime_error("--log-level needs a value");
                fabsim::set_log_level(fabsim::log_level_from_string(argv[++i]));
            } else {
                std::fprintf(stderr, "fabcontrol_demo: unknown argument '%s'\n", arg.c_str());
                return 2;
            }
        }
        // The demo narrates itself; warnings from refused commands would
        // interleave with it.
        if (argc == 1) fabsim::set_log_level(fabsim::LogLevel::Error);

        fabsim::EventBus bus;
        std::shared_ptr<fabsim::NdjsonFileSink> file_sink;
        if (!out_path.empty()) {
            file_sink = std::make_shared<fabsim::NdjsonFileSink>(out_path);
            bus.add_sink(file_sink);
        }

        fabtwin::ChamberConfig cc;
        cc.equipment_id = "ETCH-01";
        fabcontrol::ControllerConfig ctrl;
        ctrl.equipment_id = "ETCH-01";
        ctrl.facility_id = "FAB-A";
        ctrl.initialization_s = 3.0;
        ctrl.recovery_s = 4.0;

        Scenario s(bus, cc, ctrl);

        std::printf("FabControl demonstration -- EDUCATIONAL SIMULATOR\n");
        std::printf("equipment: %s   facility: %s\n", ctrl.equipment_id.c_str(),
                    ctrl.facility_id.c_str());
        s.show_state();

        // --- 1. a command refused by an interlock -------------------------
        s.banner("Initialize with the access door open: refused by an interlock");
        s.controller->set_door_closed(false);
        s.show(s.controller->submit(fabcontrol::Trigger::CmdInitialize, s.t));

        // --- 2. the nominal initialization --------------------------------
        s.banner("Close the door and initialize: accepted, pumps down, reaches IDLE");
        s.controller->set_door_closed(true);
        s.show(s.controller->submit(fabcontrol::Trigger::CmdInitialize, s.t));
        if (!s.advance_until(fabsim::EquipmentState::Idle, 550.0)) {
            std::fputs("    the equipment did not reach IDLE\n", stderr);
            return 1;
        }
        s.show_state();
        std::printf("    chamber pressure: %.4f Pa   chuck: %.2f K\n",
                    s.chamber->true_pressure_pa(), s.chamber->true_chuck_temperature_k());

        // --- 3. conditions in spec promote IDLE to READY ------------------
        s.banner("Conditions come into spec: the controller promotes itself to READY");
        if (!s.advance_until(fabsim::EquipmentState::Ready, 60.0)) {
            std::fputs("    the equipment did not reach READY\n", stderr);
            return 1;
        }
        s.show_state();

        // --- 4. a start refused for a missing interlock -------------------
        s.banner("Start processing with no wafer loaded: refused, with the evidence");
        s.show(s.controller->submit_start(s.recipe, "W0001", s.t));

        // --- 5. load a wafer, then a complete successful process ----------
        // This is the sequence that was impossible before the wafer-presence
        // fix: wafer presence is now a PHYSICAL fact reported by whatever
        // moves the wafer, not a side effect of the recipe it is meant to
        // gate.
        s.banner("Load wafer W0001 (as a transfer robot would): a physical fact, not a command");
        s.controller->load_wafer("W0001");
        std::printf("    wafer_present() = %s, loaded_wafer_id() = \"%s\"\n",
                    s.controller->wafer_present() ? "true" : "false",
                    s.controller->loaded_wafer_id().c_str());

        s.banner("Start processing W0001: every interlock is now satisfied");
        s.show(s.controller->submit_start(s.recipe, "W0001", s.t));
        s.show_state();

        s.banner("Run the recipe to completion");
        if (!s.advance_until(fabsim::EquipmentState::Idle, 550.0)) {
            std::fputs("    the process did not complete\n", stderr);
            return 1;
        }
        s.show_state();
        std::printf("    outcome: completed=%s  within_spec=%s\n",
                    s.chamber->outcome().completed ? "true" : "false",
                    s.chamber->outcome().within_spec ? "true" : "false");
        std::printf("    the wafer is still PHYSICALLY present until unloaded: %s\n",
                    s.controller->wafer_present() ? "true" : "false");

        s.banner("Unload the finished wafer (the transfer robot removes it)");
        s.controller->unload_wafer();
        std::printf("    wafer_present() = %s\n", s.controller->wafer_present() ? "true" : "false");

        // The process left the equipment in IDLE. Re-promote to READY so the
        // remaining steps (parameter change, emergency stop) demonstrate
        // against the same state as before this insertion.
        if (!s.advance_until(fabsim::EquipmentState::Ready, 60.0)) {
            std::fputs("    did not return to READY after unloading\n", stderr);
            return 1;
        }

        // --- 6. parameter changes are permitted in READY ------------------
        s.banner("Change a process parameter in READY: permitted");
        s.show(s.controller->submit(fabcontrol::Trigger::CmdSetParameter, s.t));

        // --- 7. emergency stop ---------------------------------------------
        s.banner("Emergency stop from READY: accepted, and it latches");
        s.show(s.controller->submit(fabcontrol::Trigger::CmdEmergencyStop, s.t));
        s.show_state();

        s.banner("Try to clear the emergency stop from software: refused");
        s.show(s.controller->submit(fabcontrol::Trigger::CmdClearEmergencyStop, s.t));
        std::printf("    Nothing else works either:\n");
        for (fabcontrol::Trigger t :
             {fabcontrol::Trigger::CmdInitialize, fabcontrol::Trigger::CmdReset,
              fabcontrol::Trigger::CmdStop}) {
            const fabcontrol::CommandResult r = s.controller->submit(t, s.t);
            std::printf("      %-26s %s (%s)\n", fabcontrol::to_string(t),
                        r.accepted() ? "accepted" : "refused",
                        fabcontrol::to_string(r.transition.reason));
        }
        std::printf("    ...but telemetry stays readable, so the halt is diagnosable:\n");
        {
            const fabcontrol::CommandResult r =
                s.controller->submit(fabcontrol::Trigger::CmdReadTelemetry, s.t);
            std::printf("      %-26s %s\n", "cmd.read_telemetry",
                        r.accepted() ? "accepted" : "refused");
        }

        s.banner("Assert the physical reset at the machine, then clear: accepted");
        s.controller->assert_physical_reset(true);
        s.show(s.controller->submit(fabcontrol::Trigger::CmdClearEmergencyStop, s.t));
        s.show_state();
        std::printf("    Note the equipment is back OFFLINE and must be initialized again --\n");
        std::printf("    clearing an emergency stop does not resume what was interrupted.\n");

        // --- 7. summary ----------------------------------------------------
        std::printf("\n");
        for (std::size_t i = 0; i < 72; ++i)
            std::printf("=");
        std::printf("\nSummary\n");
        const fabsim::Json summary = s.controller->summary();
        std::printf("  final state ............. %s\n", summary.at("state").as_string().c_str());
        std::printf("  commands accepted ....... %lld\n",
                    static_cast<long long>(summary.at("commands_accepted").as_int()));
        std::printf("  commands refused ........ %lld\n",
                    static_cast<long long>(summary.at("commands_rejected").as_int()));
        std::printf("  emergency stops ......... %lld\n",
                    static_cast<long long>(summary.at("emergency_stops").as_int()));
        std::printf("  state changes published . %lld\n",
                    static_cast<long long>(summary.at("state_changes_published").as_int()));
        std::printf("  simulated time .......... %.2f s\n", s.t);
        if (file_sink) {
            bus.flush();
            std::printf("  event log ............... %s (%lld events)\n", out_path.c_str(),
                        static_cast<long long>(file_sink->events_written()));
        }
        std::printf("\n");

        // A demonstration that refused nothing would not have demonstrated the
        // thing it exists to demonstrate.
        if (summary.at("commands_rejected").as_int() == 0) {
            std::fputs("fabcontrol_demo: no command was refused; the scenario did not run\n",
                       stderr);
            return 1;
        }
        return 0;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "fabcontrol_demo: %s\n", e.what());
        return 1;
    }
}

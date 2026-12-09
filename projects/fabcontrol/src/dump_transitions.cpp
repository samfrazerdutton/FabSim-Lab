// Emits the C++ implementation's complete transition enumeration as JSON.
//
//     fabcontrol_dump_transitions out.json
//     fabcontrol_dump_transitions            # to stdout
//
// tests/test_cross_language_transitions.py compares this against the Rust
// implementation's enumeration and fails on any disagreement. See
// docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md.

#include <cstdio>
#include <exception>
#include <string>

#include "fabcontrol/state_machine.hpp"

int main(int argc, char** argv) {
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") {
                std::puts("fabcontrol_dump_transitions [OUTPUT.json]");
                std::puts("");
                std::puts("Writes the complete FabControl state-machine transition enumeration");
                std::puts("as JSON: every (state, trigger, interlock-mask, physical-reset) case.");
                std::puts("With no argument, writes to stdout.");
                return 0;
            }
        }
        if (argc > 2) {
            std::fputs("fabcontrol_dump_transitions: expected at most one output path\n", stderr);
            return 2;
        }

        const std::string json = fabcontrol::enumerate_all_json().dump();

        if (argc == 2) {
            const std::string path = argv[1];
            std::FILE* f = std::fopen(path.c_str(), "wb");
            if (f == nullptr) {
                std::fprintf(stderr, "fabcontrol_dump_transitions: cannot open %s\n", path.c_str());
                return 1;
            }
            // fclose() is called unconditionally, not folded into the success
            // check with &&: short-circuit evaluation would skip it entirely
            // on a short write, leaking the file descriptor on exactly the
            // failure path where cleanup matters most.
            const std::size_t written = std::fwrite(json.data(), 1, json.size(), f);
            const bool write_ok = (written == json.size());
            const bool close_ok = (std::fclose(f) == 0);
            if (!write_ok || !close_ok) {
                std::fprintf(stderr, "fabcontrol_dump_transitions: write to %s failed\n",
                             path.c_str());
                return 1;
            }
            std::fprintf(stderr, "wrote %zu bytes to %s\n", json.size(), path.c_str());
            return 0;
        }

        std::fwrite(json.data(), 1, json.size(), stdout);
        return 0;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "fabcontrol_dump_transitions: %s\n", e.what());
        return 1;
    }
}

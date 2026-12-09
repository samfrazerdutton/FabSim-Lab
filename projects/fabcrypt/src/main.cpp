// fabcrypt_demo -- encrypts real defect.statistics metrics from several
// simulated facilities, aggregates them under CKKS with no decryption in
// between, reveals only the final sum, and compares it against the true
// plaintext sum to report CKKS's actual measured approximation error.
//
//   build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json
//       --set facility_id=FAB-A --out runs/fabcrypt_facility_a.ndjson
//   build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json
//       --set facility_id=FAB-B --set run.seed=7 --out runs/fabcrypt_facility_b.ndjson
//   build/bin/fabcrypt_demo --facility-log runs/fabcrypt_facility_a.ndjson
//       --facility-log runs/fabcrypt_facility_b.ndjson --out runs/fabcrypt
//
// EDUCATIONAL SIMULATOR. See docs/THREAT_MODEL.md for exactly what this
// pipeline does and does not protect -- "we used homomorphic encryption"
// is not, by itself, a privacy guarantee.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "fabcrypt/aggregator.hpp"
#include "fabcrypt/evaluator.hpp"
#include "fabcrypt/facility.hpp"
#include "fabcrypt/openfhe_backend.hpp"
#include "fabsim/event_bus.hpp"

namespace {

const std::vector<std::string> kMetricNames = {"defects_per_wafer", "pass_rate", "review_rate",
                                               "reject_rate"};

void print_usage() {
    std::fputs(
        "fabcrypt_demo -- encrypted cross-facility aggregation of real defect.statistics\n"
        "\n"
        "Usage:\n"
        "  fabcrypt_demo --facility-log <file> [--facility-log <file> ...] --out <dir> [options]\n"
        "  fabcrypt_demo --combined-log <file> --out <dir> [options]\n"
        "\n"
        "Options:\n"
        "  --facility-log <file>  a wafervision_demo NDJSON log; repeatable, need >= 2\n"
        "  --combined-log <file>  one NDJSON log (e.g. fabsim_unified_demo's) holding\n"
        "                         >= 2 facilities' own defect.statistics events,\n"
        "                         distinguished by envelope facility_id -- an\n"
        "                         alternative to repeated --facility-log, not\n"
        "                         combinable with it\n"
        "  --out <dir>            directory for ciphertext files and the published event log\n"
        "  --weighted             weight each facility by its wafers_inspected (needs depth 1)\n"
        "  --help                 this message\n",
        stdout);
}

struct FacilityData {
    std::string facility_id;
    std::vector<double> values;
    double weight = 0.0;
    bool has_weight = false;
};

// Reads the LAST defect.statistics event in the log (the final, fully
// accumulated window a real run publishes at the end) and pulls out this
// demo's fixed metric set, in a fixed order, plus wafers_inspected as an
// optional weight.
FacilityData read_facility(const std::string& path) {
    const std::vector<fabsim::Envelope> events = fabsim::read_ndjson_log(path);
    const fabsim::Envelope* found = nullptr;
    for (const auto& e : events) {
        if (e.event_type == fabsim::EventType::DefectStatistics) found = &e;
    }
    if (found == nullptr) {
        throw std::runtime_error("fabcrypt_demo: no defect.statistics event found in '" + path +
                                 "'");
    }

    FacilityData d;
    d.facility_id = found->facility_id;
    const fabsim::Json& metrics = found->payload.at("metrics");
    for (const auto& name : kMetricNames) {
        d.values.push_back(metrics.contains(name) ? metrics.at(name).as_double() : 0.0);
    }
    if (found->payload.contains("wafers_inspected")) {
        d.has_weight = true;
        d.weight = static_cast<double>(found->payload.at("wafers_inspected").as_int());
    }
    return d;
}

// Scans one combined log once for every distinct facility_id's LAST
// defect.statistics event, in first-seen order -- the multi-facility
// counterpart of read_facility() above, for a log like
// fabsim_unified_demo's where several facilities already share one bus and
// one file instead of one file each.
std::vector<FacilityData> read_facilities_from_combined_log(const std::string& path) {
    const std::vector<fabsim::Envelope> events = fabsim::read_ndjson_log(path);
    std::vector<std::string> order;
    std::unordered_map<std::string, const fabsim::Envelope*> last_by_facility;
    for (const auto& e : events) {
        if (e.event_type != fabsim::EventType::DefectStatistics) continue;
        if (last_by_facility.find(e.facility_id) == last_by_facility.end()) {
            order.push_back(e.facility_id);
        }
        last_by_facility[e.facility_id] = &e;
    }

    std::vector<FacilityData> out;
    for (const auto& facility_id : order) {
        const fabsim::Envelope& found = *last_by_facility.at(facility_id);
        FacilityData d;
        d.facility_id = found.facility_id;
        const fabsim::Json& metrics = found.payload.at("metrics");
        for (const auto& name : kMetricNames) {
            d.values.push_back(metrics.contains(name) ? metrics.at(name).as_double() : 0.0);
        }
        if (found.payload.contains("wafers_inspected")) {
            d.has_weight = true;
            d.weight = static_cast<double>(found.payload.at("wafers_inspected").as_int());
        }
        out.push_back(std::move(d));
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> facility_logs;
    std::string combined_log;
    std::string out_dir;
    bool weighted = false;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            print_usage();
            return 0;
        } else if (a == "--facility-log") {
            if (i + 1 >= argc) {
                std::fputs("fabcrypt_demo: --facility-log needs a path\n", stderr);
                return 2;
            }
            facility_logs.emplace_back(argv[++i]);
        } else if (a == "--combined-log") {
            if (i + 1 >= argc) {
                std::fputs("fabcrypt_demo: --combined-log needs a path\n", stderr);
                return 2;
            }
            combined_log = argv[++i];
        } else if (a == "--out") {
            if (i + 1 >= argc) {
                std::fputs("fabcrypt_demo: --out needs a directory\n", stderr);
                return 2;
            }
            out_dir = argv[++i];
        } else if (a == "--weighted") {
            weighted = true;
        } else {
            std::fprintf(stderr, "fabcrypt_demo: unknown argument '%s'\n", a.c_str());
            print_usage();
            return 2;
        }
    }

    if (!facility_logs.empty() && !combined_log.empty()) {
        std::fputs("fabcrypt_demo: --facility-log and --combined-log are not combinable\n\n",
                   stderr);
        print_usage();
        return 2;
    }
    if (facility_logs.empty() && combined_log.empty()) {
        std::fputs("fabcrypt_demo: need --facility-log (>= 2) or --combined-log, plus --out\n\n",
                   stderr);
        print_usage();
        return 2;
    }
    if (out_dir.empty()) {
        std::fputs("fabcrypt_demo: --out is required\n\n", stderr);
        print_usage();
        return 2;
    }
    if (!facility_logs.empty() && facility_logs.size() < 2) {
        std::fputs("fabcrypt_demo: --facility-log needs at least 2 entries\n\n", stderr);
        print_usage();
        return 2;
    }

    try {
        std::vector<FacilityData> facilities;
        if (!combined_log.empty()) {
            facilities = read_facilities_from_combined_log(combined_log);
            if (facilities.size() < 2) {
                throw std::runtime_error("--combined-log '" + combined_log +
                                         "' contains fewer than 2 distinct facilities' "
                                         "defect.statistics events");
            }
        } else {
            for (const auto& path : facility_logs)
                facilities.push_back(read_facility(path));
        }

        fabcrypt::OpenfheConfig cfg;
        cfg.slot_count = static_cast<std::int64_t>(kMetricNames.size());
        cfg.multiplicative_depth = weighted ? 1 : 0;
        // OpenFHE's HEStd_128_classic default enforces a ring-dimension floor
        // that rises with multiplicative depth: 8192 is fine at depth 0 but
        // refused at depth 1 ("does not comply with HE standards
        // recommendation (16384)"), confirmed when this backend is built --
        // see the same finding in tests/test_backend.cpp's small_config().
        cfg.ring_dimension = weighted ? 16384 : 8192;
        const fabcrypt::OpenfheBackend backend(cfg);

        fabsim::EventBus bus;
        const std::string log_path = out_dir + "/events.ndjson";
        bus.add_sink(std::make_shared<fabsim::NdjsonFileSink>(log_path));
        fabsim::Publisher publisher(bus, "fabcrypt", facilities.front().facility_id, 20261208);

        std::vector<fabsim::EncryptedAnalyticsRequestPayload> requests;
        std::vector<double> true_sum(kMetricNames.size(), 0.0);

        const std::string request_id = "AGG-0001";
        for (std::size_t i = 0; i < facilities.size(); ++i) {
            const FacilityData& f = facilities[i];
            const fabcrypt::Facility facility(f.facility_id, backend);
            const std::string ct_path = out_dir + "/ciphertext_" + std::to_string(i) + ".bin";
            const double* weight_ptr = (weighted && f.has_weight) ? &f.weight : nullptr;
            auto payload =
                facility.build_request(request_id, kMetricNames, f.values, ct_path, weight_ptr);

            const double w = (weighted && f.has_weight) ? f.weight : 1.0;
            for (std::size_t k = 0; k < kMetricNames.size(); ++k)
                true_sum[k] += f.values[k] * w;

            publisher.publish(fabsim::EventType::EncryptedAnalyticsRequest, 0.0, "",
                              payload.to_json());
            requests.push_back(std::move(payload));
        }
        const fabcrypt::Aggregator aggregator(backend);
        const fabcrypt::Ciphertext aggregate = aggregator.aggregate(requests);

        const fabcrypt::Evaluator evaluator(backend);
        const std::vector<double> revealed = evaluator.reveal(aggregate, kMetricNames.size());

        std::printf("FabCrypt: %zu facilities, request %s\n", facilities.size(),
                    request_id.c_str());
        std::printf("  backend ............. %s (ring=%lld, scaling_bits=%lld, depth=%lld)\n",
                    backend.name().c_str(),
                    static_cast<long long>(backend.scheme_params().ring_dimension),
                    static_cast<long long>(backend.scheme_params().scaling_bits),
                    static_cast<long long>(backend.scheme_params().multiplicative_depth));
        std::printf("  weighted ............ %s\n", weighted ? "yes (by wafers_inspected)" : "no");
        std::printf("\n  %-20s %12s %12s %12s\n", "metric", "true sum", "decrypted", "abs error");
        double worst_err = 0.0;
        for (std::size_t k = 0; k < kMetricNames.size(); ++k) {
            const double err = std::fabs(revealed[k] - true_sum[k]);
            worst_err = std::max(worst_err, err);
            std::printf("  %-20s %12.6f %12.6f %12.3e\n", kMetricNames[k].c_str(), true_sum[k],
                        revealed[k], err);
        }
        std::printf("\n  worst absolute error across all metrics: %.3e\n", worst_err);
        std::printf("  event log ........... %s (%lld events)\n", log_path.c_str(),
                    static_cast<long long>(bus.published()));

        if (worst_err > 1e-3) {
            std::fputs(
                "fabcrypt_demo: CKKS error exceeded the sanity bound of 1e-3 -- "
                "something is wrong, this is not normal CKKS noise\n",
                stderr);
            return 1;
        }
        return 0;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "fabcrypt_demo: %s\n", e.what());
        return 1;
    }
}

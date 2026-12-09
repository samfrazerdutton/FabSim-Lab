#include "fabcrypt/aggregator.hpp"
#include "fabcrypt/evaluator.hpp"
#include "fabcrypt/facility.hpp"
#include "fabcrypt/openfhe_backend.hpp"
#include "fabcrypt/reference_backend.hpp"

#include <cstdio>
#include <stdexcept>

#include "fabsim/test_harness.hpp"

using namespace fabcrypt;

namespace {

struct TempPaths {
    std::vector<std::string> paths;
    ~TempPaths() {
        for (const auto& p : paths)
            std::remove(p.c_str());
    }
    std::string next() {
        paths.push_back("fabcrypt_test_agg_" + std::to_string(paths.size()) + ".bin");
        return paths.back();
    }
};

}  // namespace

FABSIM_TEST(aggregating_three_facilities_recovers_the_true_sum_reference_backend) {
    ReferenceBackend backend(3);
    TempPaths tmp;
    std::vector<fabsim::EncryptedAnalyticsRequestPayload> requests;
    const std::vector<std::vector<double>> contributions = {
        {1.0, 2.0, 3.0}, {10.0, 20.0, 30.0}, {100.0, 200.0, 300.0}};
    for (std::size_t i = 0; i < contributions.size(); ++i) {
        Facility f("FAB-" + std::to_string(i), backend);
        requests.push_back(f.build_request("AGG-1", {"a", "b", "c"}, contributions[i], tmp.next()));
    }

    const Aggregator aggregator(backend);
    const Ciphertext aggregate = aggregator.aggregate(requests);
    const Evaluator evaluator(backend);
    const std::vector<double> revealed = evaluator.reveal(aggregate, 3);

    CHECK_EQ(revealed[0], 111.0);
    CHECK_EQ(revealed[1], 222.0);
    CHECK_EQ(revealed[2], 333.0);
}

FABSIM_TEST(aggregating_two_facilities_recovers_the_true_sum_within_ckks_tolerance) {
    OpenfheConfig cfg;
    cfg.ring_dimension = 8192;
    cfg.scaling_bits = 45;
    cfg.slot_count = 3;
    OpenfheBackend backend(cfg);
    TempPaths tmp;

    Facility a("FAB-A", backend), b("FAB-B", backend);
    std::vector<fabsim::EncryptedAnalyticsRequestPayload> requests;
    requests.push_back(a.build_request("AGG-2", {"x", "y", "z"}, {1.5, 2.5, 3.5}, tmp.next()));
    requests.push_back(b.build_request("AGG-2", {"x", "y", "z"}, {10.0, 20.0, 30.0}, tmp.next()));

    const Aggregator aggregator(backend);
    const Ciphertext aggregate = aggregator.aggregate(requests);
    const Evaluator evaluator(backend);
    const std::vector<double> revealed = evaluator.reveal(aggregate, 3);

    CHECK_NEAR(revealed[0], 11.5, 1e-5);
    CHECK_NEAR(revealed[1], 22.5, 1e-5);
    CHECK_NEAR(revealed[2], 33.5, 1e-5);
}

FABSIM_TEST(weighted_aggregation_matches_a_weighted_true_sum) {
    OpenfheConfig cfg;
    // depth=1 below needs OpenFHE's depth-1 HEStd_128_classic ring floor
    // (16384), same finding as test_backend.cpp's small_config().
    cfg.ring_dimension = 16384;
    cfg.scaling_bits = 45;
    cfg.slot_count = 2;
    cfg.multiplicative_depth = 1;
    OpenfheBackend backend(cfg);
    TempPaths tmp;

    Facility a("FAB-A", backend), b("FAB-B", backend);
    const double wa = 10.0, wb = 40.0;
    std::vector<fabsim::EncryptedAnalyticsRequestPayload> requests;
    requests.push_back(a.build_request("AGG-3", {"x", "y"}, {2.0, 4.0}, tmp.next(), &wa));
    requests.push_back(b.build_request("AGG-3", {"x", "y"}, {3.0, 5.0}, tmp.next(), &wb));

    const Aggregator aggregator(backend);
    const Ciphertext aggregate = aggregator.aggregate(requests);
    const Evaluator evaluator(backend);
    const std::vector<double> revealed = evaluator.reveal(aggregate, 2);

    CHECK_NEAR(revealed[0], 2.0 * wa + 3.0 * wb, 1e-4);
    CHECK_NEAR(revealed[1], 4.0 * wa + 5.0 * wb, 1e-4);
}

FABSIM_TEST(aggregate_rejects_a_request_id_mismatch) {
    ReferenceBackend backend(2);
    TempPaths tmp;
    Facility a("FAB-A", backend), b("FAB-B", backend);
    std::vector<fabsim::EncryptedAnalyticsRequestPayload> requests;
    requests.push_back(a.build_request("AGG-X", {"x", "y"}, {1.0, 2.0}, tmp.next()));
    requests.push_back(b.build_request("AGG-Y", {"x", "y"}, {1.0, 2.0}, tmp.next()));

    const Aggregator aggregator(backend);
    CHECK_THROWS_AS(aggregator.aggregate(requests), std::invalid_argument);
}

FABSIM_TEST(aggregate_rejects_a_metric_names_mismatch) {
    ReferenceBackend backend(2);
    TempPaths tmp;
    Facility a("FAB-A", backend), b("FAB-B", backend);
    std::vector<fabsim::EncryptedAnalyticsRequestPayload> requests;
    requests.push_back(a.build_request("AGG-Z", {"x", "y"}, {1.0, 2.0}, tmp.next()));
    requests.push_back(b.build_request("AGG-Z", {"p", "q"}, {1.0, 2.0}, tmp.next()));

    const Aggregator aggregator(backend);
    CHECK_THROWS_AS(aggregator.aggregate(requests), std::invalid_argument);
}

FABSIM_TEST(aggregate_rejects_an_empty_request_list) {
    ReferenceBackend backend(2);
    const Aggregator aggregator(backend);
    CHECK_THROWS_AS(aggregator.aggregate({}), std::invalid_argument);
}

FABSIM_TEST_MAIN()

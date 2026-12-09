// Checkable claims from docs/THREAT_MODEL.md, verified directly rather than
// just asserted in prose. If one of these ever fails, the threat model
// document is wrong and must be corrected to match the code, not the other
// way around.

#include "fabcrypt/facility.hpp"
#include "fabcrypt/openfhe_backend.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "fabsim/sha256.hpp"
#include "fabsim/test_harness.hpp"

using namespace fabcrypt;

FABSIM_TEST(public_metadata_is_readable_without_the_secret_key) {
    // "metric_names, slot_count, scheme and weight are public by
    // construction" -- checked by reading them straight off the published
    // JSON payload, which is exactly what an eavesdropper or the analytics
    // service itself sees, with no key of any kind.
    OpenfheConfig cfg;
    cfg.slot_count = 2;
    OpenfheBackend backend(cfg);
    Facility facility("FAB-A", backend);
    const double weight = 7.5;
    const std::string path = "fabcrypt_test_threat_ct.bin";
    const auto payload = facility.build_request("AGG-T", {"secret_metric_a", "secret_metric_b"},
                                                {1.0, 2.0}, path, &weight);
    const fabsim::Json j = payload.to_json();

    CHECK_EQ(j.at("metric_names").size(), std::size_t(2));
    CHECK_EQ(j.at("slot_count").as_int(), std::int64_t(2));
    CHECK_EQ(j.at("weight").as_double(), 7.5);
    CHECK_EQ(j.at("scheme").at("backend").as_string(), std::string("openfhe_cpu"));
    std::remove(path.c_str());
}

FABSIM_TEST(the_digest_is_integrity_only_and_detects_accidental_corruption) {
    // "digest_sha256 is an integrity check, not authentication" -- the part
    // that IS true (detecting accidental corruption) is checked here. The
    // part that is NOT true (that it stops a malicious substitution) is
    // checked by the next test: a attacker can simply recompute a fresh,
    // internally-consistent digest over different, entirely valid-looking
    // ciphertext bytes, which is exactly why a digest alone is not
    // authentication.
    OpenfheConfig cfg;
    cfg.slot_count = 2;
    OpenfheBackend backend(cfg);
    Facility facility("FAB-A", backend);
    const std::string path = "fabcrypt_test_threat_digest.bin";
    const auto payload = facility.build_request("AGG-T", {"a", "b"}, {1.0, 2.0}, path);

    std::FILE* f = std::fopen(path.c_str(), "r+b");
    REQUIRE(f != nullptr);
    std::fseek(f, 0, SEEK_SET);
    unsigned char byte = 0xFF;
    std::fwrite(&byte, 1, 1, f);
    std::fclose(f);

    std::FILE* f2 = std::fopen(path.c_str(), "rb");
    REQUIRE(f2 != nullptr);
    std::fseek(f2, 0, SEEK_END);
    const long size = std::ftell(f2);
    std::fseek(f2, 0, SEEK_SET);
    std::vector<std::uint8_t> corrupted(static_cast<std::size_t>(size));
    const std::size_t n = std::fread(corrupted.data(), 1, corrupted.size(), f2);
    std::fclose(f2);
    REQUIRE(n == corrupted.size());

    // The digest recorded in the payload (computed before corruption) no
    // longer matches the file on disk -- this is the whole, limited claim.
    CHECK_NE(fabsim::sha256_hex(corrupted), payload.ciphertext.digest_sha256);
    std::remove(path.c_str());
}

FABSIM_TEST(a_substituted_ciphertext_gets_its_own_valid_looking_digest) {
    // This is the authentication gap stated explicitly: nothing in the
    // schema or this code stops a party who can write to ciphertext.path
    // from substituting an entirely different, validly-encrypted
    // ciphertext (e.g. encrypting a lie instead of real defect data) and
    // publishing a fresh, self-consistent digest over it. A digest proves
    // "this is the file I hashed," never "this file's contents are true."
    OpenfheConfig cfg;
    cfg.slot_count = 2;
    OpenfheBackend backend(cfg);
    Facility honest("FAB-A", backend);
    Facility lying("FAB-A", backend);  // same facility id -- the point is the content, not identity
    const std::string path = "fabcrypt_test_threat_substitute.bin";

    const auto honest_payload = honest.build_request("AGG-T", {"a", "b"}, {1.0, 2.0}, path);
    const std::string honest_digest = honest_payload.ciphertext.digest_sha256;

    // Overwrite the same path with a *different*, still perfectly valid
    // encrypted request.
    const auto lying_payload = lying.build_request("AGG-T", {"a", "b"}, {999.0, -999.0}, path);

    CHECK_NE(lying_payload.ciphertext.digest_sha256, honest_digest);
    // Both payloads pass every check this codebase has (to_json() does not
    // throw for either) -- there is no mechanism here that would catch the
    // substitution. That absence is the point being demonstrated.
    (void)lying_payload.to_json();
    std::remove(path.c_str());
}

FABSIM_TEST_MAIN()

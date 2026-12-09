// Tests against the common CkksBackend interface, run against both real
// implementations. The important property for OpenfheBackend is that this
// is genuine CKKS: encrypt/decrypt recovers the original value only to
// within CKKS's own approximation error, never exactly, and that error is
// measured here, not asserted to be zero.

#include "fabcrypt/openfhe_backend.hpp"
#include "fabcrypt/reference_backend.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "fabsim/test_harness.hpp"

using namespace fabcrypt;

namespace {

fabcrypt::OpenfheConfig small_config(std::int64_t depth = 0) {
    OpenfheConfig cfg;
    // OpenFHE's HEStd_128_classic default enforces a ring dimension floor
    // that rises with multiplicative depth: 8192 suffices at depth 0 but
    // is refused at depth 1 ("does not comply with HE standards
    // recommendation (16384)"), confirmed by running this test.
    cfg.ring_dimension = depth >= 1 ? 16384 : 8192;
    cfg.scaling_bits = 45;
    cfg.slot_count = 4;
    cfg.multiplicative_depth = depth;
    return cfg;
}

}  // namespace

FABSIM_TEST(openfhe_encrypt_decrypt_round_trips_within_ckks_tolerance) {
    OpenfheBackend backend(small_config());
    const std::vector<double> values = {1.5, -2.25, 0.0, 100.0};
    const Ciphertext ct = backend.encrypt(values);
    const std::vector<double> recovered = backend.decrypt(ct, values.size());
    REQUIRE(recovered.size() == values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        CHECK_NEAR(recovered[i], values[i], 1e-6);
    }
}

FABSIM_TEST(openfhe_homomorphic_addition_matches_the_true_plaintext_sum) {
    OpenfheBackend backend(small_config());
    const std::vector<double> a = {1.0, 2.0, 3.0, 4.0};
    const std::vector<double> b = {10.0, 20.0, 30.0, 40.0};
    const Ciphertext sum = backend.add(backend.encrypt(a), backend.encrypt(b));
    const std::vector<double> revealed = backend.decrypt(sum, a.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK_NEAR(revealed[i], a[i] + b[i], 1e-6);
    }
}

FABSIM_TEST(openfhe_multiply_plain_scales_every_slot) {
    OpenfheBackend backend(small_config(/*depth=*/1));
    const std::vector<double> a = {1.0, 2.0, 3.0, 4.0};
    const Ciphertext scaled = backend.multiply_plain(backend.encrypt(a), 2.5);
    const std::vector<double> revealed = backend.decrypt(scaled, a.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK_NEAR(revealed[i], a[i] * 2.5, 1e-5);
    }
}

FABSIM_TEST(openfhe_multiply_plain_is_refused_at_depth_zero) {
    OpenfheBackend backend(small_config(/*depth=*/0));
    const Ciphertext ct = backend.encrypt({1.0, 2.0, 3.0, 4.0});
    CHECK_THROWS_AS(backend.multiply_plain(ct, 2.0), std::invalid_argument);
}

FABSIM_TEST(openfhe_serialize_deserialize_round_trips_and_still_decrypts) {
    OpenfheBackend backend(small_config());
    const std::vector<double> values = {7.0, 8.0, 9.0, 10.0};
    const Ciphertext ct = backend.encrypt(values);
    const std::vector<std::uint8_t> bytes = backend.serialize(ct);
    REQUIRE(!bytes.empty());
    const Ciphertext back = backend.deserialize(bytes);
    const std::vector<double> revealed = backend.decrypt(back, values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        CHECK_NEAR(revealed[i], values[i], 1e-6);
    }
}

FABSIM_TEST(openfhe_a_ciphertext_from_a_different_instance_is_refused) {
    OpenfheBackend a(small_config());
    OpenfheBackend b(small_config());
    const Ciphertext ct_a = a.encrypt({1.0, 2.0, 3.0, 4.0});
    const Ciphertext ct_b = b.encrypt({1.0, 2.0, 3.0, 4.0});
    CHECK_THROWS_AS(a.add(ct_a, ct_b), std::invalid_argument);
    CHECK_THROWS_AS(a.decrypt(ct_b, 4), std::invalid_argument);
}

FABSIM_TEST(openfhe_a_reference_backend_ciphertext_is_refused) {
    OpenfheBackend real(small_config());
    ReferenceBackend fake(4);
    const Ciphertext fake_ct = fake.encrypt({1.0, 2.0, 3.0, 4.0});
    CHECK_THROWS_AS(real.decrypt(fake_ct, 4), std::invalid_argument);
}

// Not a formal security proof -- just a sanity check that the ciphertext is
// not trivially the plaintext bytes sitting in the clear. See
// docs/THREAT_MODEL.md for what *is* actually claimed.
FABSIM_TEST(openfhe_serialized_ciphertext_does_not_contain_the_raw_plaintext_bytes) {
    OpenfheBackend backend(small_config());
    const double marker = 123456789.987654321;
    const std::vector<double> values = {marker, 0.0, 0.0, 0.0};
    const std::vector<std::uint8_t> bytes = backend.serialize(backend.encrypt(values));

    std::uint8_t marker_bytes[sizeof(double)];
    std::memcpy(marker_bytes, &marker, sizeof(double));
    bool found = false;
    if (bytes.size() >= sizeof(double)) {
        for (std::size_t i = 0; i + sizeof(double) <= bytes.size() && !found; ++i) {
            if (std::memcmp(bytes.data() + i, marker_bytes, sizeof(double)) == 0) found = true;
        }
    }
    CHECK(!found);
}

FABSIM_TEST(reference_backend_is_explicitly_not_encryption) {
    // The whole point of this backend: its "ciphertext" bytes ARE the
    // plaintext, verifiably. A real backend must never pass this test.
    ReferenceBackend backend(4);
    const double marker = 42.5;
    const std::vector<double> values = {marker, 1.0, 2.0, 3.0};
    const std::vector<std::uint8_t> bytes = backend.serialize(backend.encrypt(values));

    std::uint8_t marker_bytes[sizeof(double)];
    std::memcpy(marker_bytes, &marker, sizeof(double));
    bool found = false;
    for (std::size_t i = 0; i + sizeof(double) <= bytes.size() && !found; ++i) {
        if (std::memcmp(bytes.data() + i, marker_bytes, sizeof(double)) == 0) found = true;
    }
    CHECK(found);
    CHECK_EQ(backend.name(), std::string("reference_cpu"));
}

FABSIM_TEST(reference_backend_add_and_multiply_are_exact) {
    ReferenceBackend backend(4);
    const std::vector<double> a = {1.0, 2.0, 3.0, 4.0};
    const std::vector<double> b = {10.0, 20.0, 30.0, 40.0};
    const Ciphertext sum = backend.add(backend.encrypt(a), backend.encrypt(b));
    const std::vector<double> revealed = backend.decrypt(sum, 4);
    for (std::size_t i = 0; i < 4; ++i)
        CHECK_EQ(revealed[i], a[i] + b[i]);

    const Ciphertext scaled = backend.multiply_plain(backend.encrypt(a), 3.0);
    const std::vector<double> scaled_out = backend.decrypt(scaled, 4);
    for (std::size_t i = 0; i < 4; ++i)
        CHECK_EQ(scaled_out[i], a[i] * 3.0);
}

FABSIM_TEST_MAIN()

#include "fabcrypt/facility.hpp"
#include "fabcrypt/reference_backend.hpp"

#include <cstdio>
#include <stdexcept>

#include "fabsim/sha256.hpp"
#include "fabsim/test_harness.hpp"

using namespace fabcrypt;

namespace {

std::vector<std::uint8_t> read_whole_file(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    REQUIRE(f != nullptr);
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    const std::size_t read_count = std::fread(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
    CHECK_EQ(read_count, bytes.size());
    return bytes;
}

}  // namespace

FABSIM_TEST(build_request_writes_a_ciphertext_file_matching_its_own_digest) {
    ReferenceBackend backend(2);
    Facility facility("FAB-A", backend);
    const std::string path = "fabcrypt_test_ciphertext.bin";

    const auto payload = facility.build_request("AGG-TEST", {"a", "b"}, {1.0, 2.0}, path);

    const std::vector<std::uint8_t> on_disk = read_whole_file(path);
    CHECK_EQ(static_cast<std::int64_t>(on_disk.size()), payload.ciphertext.bytes_len);
    CHECK_EQ(fabsim::sha256_hex(on_disk), payload.ciphertext.digest_sha256);
    std::remove(path.c_str());
}

FABSIM_TEST(build_request_payload_is_schema_valid) {
    ReferenceBackend backend(2);
    Facility facility("FAB-A", backend);
    const std::string path = "fabcrypt_test_ciphertext2.bin";
    const auto payload = facility.build_request("AGG-TEST", {"a", "b"}, {1.0, 2.0}, path);
    // to_json() itself validates every required field and throws on any
    // violation -- a successful call is the check.
    (void)payload.to_json();
    std::remove(path.c_str());
}

FABSIM_TEST(build_request_rejects_a_values_metric_names_length_mismatch) {
    ReferenceBackend backend(3);
    Facility facility("FAB-A", backend);
    CHECK_THROWS_AS(facility.build_request("AGG-TEST", {"a", "b", "c"}, {1.0, 2.0}, "x.bin"),
                    std::invalid_argument);
}

FABSIM_TEST(build_request_carries_the_weight_when_given) {
    ReferenceBackend backend(2);
    Facility facility("FAB-A", backend);
    const std::string path = "fabcrypt_test_ciphertext3.bin";
    const double weight = 25.0;
    const auto payload = facility.build_request("AGG-TEST", {"a", "b"}, {1.0, 2.0}, path, &weight);
    CHECK(payload.has_weight);
    CHECK_EQ(payload.weight, 25.0);
    std::remove(path.c_str());
}

FABSIM_TEST_MAIN()

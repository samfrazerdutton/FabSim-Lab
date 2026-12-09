// Standard FIPS 180-4 test vectors, not remembered output: a failure here
// means the implementation is wrong, not that some unrelated number moved.

#include "fabsim/sha256.hpp"

#include <string>

#include "fabsim/test_harness.hpp"

using namespace fabsim;

FABSIM_TEST(empty_string) {
    CHECK_EQ(sha256_hex(std::string("")),
             std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
}

FABSIM_TEST(abc) {
    CHECK_EQ(sha256_hex(std::string("abc")),
             std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

FABSIM_TEST(the_two_block_vector) {
    // FIPS 180-4's own second example: 448 bits, chosen specifically so
    // padding crosses into a second 64-byte block.
    CHECK_EQ(sha256_hex(std::string("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
}

FABSIM_TEST(output_is_32_bytes_64_hex_chars) {
    const std::string hex = sha256_hex(std::string("anything"));
    CHECK_EQ(hex.size(), std::size_t(64));
    for (char c : hex) {
        CHECK((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
}

FABSIM_TEST(different_input_gives_a_different_digest) {
    CHECK_NE(sha256_hex(std::string("a")), sha256_hex(std::string("b")));
}

FABSIM_TEST(same_input_is_deterministic) {
    CHECK_EQ(sha256_hex(std::string("determinism matters here")),
             sha256_hex(std::string("determinism matters here")));
}

FABSIM_TEST_MAIN()

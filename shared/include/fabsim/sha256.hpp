// FabSim-Lab shared: SHA-256 (FIPS 180-4).
//
// Written from scratch rather than linking a crypto library, for the same
// reason the rest of the C++ core has no third-party dependencies (ADR
// 0002): this is the one place outside FabCrypt's CKKS backend that needs a
// cryptographic primitive, and SHA-256 is small and precisely specified
// enough that implementing it is the more honest choice than pulling in
// OpenSSL for one function. It is used for integrity digests only (e.g.
// encrypted_analytics_request.schema.json's ciphertext.digest_sha256) --
// never for anything that needs to resist a chosen-prefix or length-extension
// attack, where a dedicated, audited library would be the right choice.
//
// Verified against the standard FIPS 180-4 test vectors in
// shared/tests/test_sha256.cpp, including the empty string and "abc".

#ifndef FABSIM_SHA256_HPP
#define FABSIM_SHA256_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace fabsim {

// 32 raw digest bytes.
std::vector<std::uint8_t> sha256(const std::uint8_t* data, std::size_t len);

// Convenience: lowercase hex, 64 characters -- the exact shape
// encrypted_analytics_request.schema.json's digest_sha256 requires.
std::string sha256_hex(const std::uint8_t* data, std::size_t len);
std::string sha256_hex(const std::vector<std::uint8_t>& data);
std::string sha256_hex(const std::string& data);

}  // namespace fabsim

#endif  // FABSIM_SHA256_HPP

#include "fabsim/sha256.hpp"

#include <array>
#include <cstdio>

namespace fabsim {

namespace {

// FIPS 180-4 section 4.2.2: the first 32 bits of the fractional parts of the
// cube roots of the first 64 primes.
constexpr std::array<std::uint32_t, 64> kRoundConstants = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U,
};

std::uint32_t rotr(std::uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

}  // namespace

std::vector<std::uint8_t> sha256(const std::uint8_t* data, std::size_t len) {
    // Section 5.1.1: pad with 0x80, zeros, then the 64-bit big-endian bit
    // length, to a multiple of 64 bytes.
    std::vector<std::uint8_t> msg(data, data + len);
    const std::uint64_t bit_len = static_cast<std::uint64_t>(len) * 8ULL;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56)
        msg.push_back(0x00);
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFFU));
    }

    // Section 5.3.3: the eight initial hash values (first 32 bits of the
    // fractional parts of the square roots of the first 8 primes).
    std::array<std::uint32_t, 8> h = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                      0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};

    for (std::size_t block = 0; block < msg.size(); block += 64) {
        std::array<std::uint32_t, 64> w{};
        for (int t = 0; t < 16; ++t) {
            const std::size_t i = block + static_cast<std::size_t>(t) * 4;
            w[static_cast<std::size_t>(t)] = (static_cast<std::uint32_t>(msg[i]) << 24) |
                                             (static_cast<std::uint32_t>(msg[i + 1]) << 16) |
                                             (static_cast<std::uint32_t>(msg[i + 2]) << 8) |
                                             static_cast<std::uint32_t>(msg[i + 3]);
        }
        for (int t = 16; t < 64; ++t) {
            const std::uint32_t s0 = rotr(w[static_cast<std::size_t>(t) - 15], 7) ^
                                     rotr(w[static_cast<std::size_t>(t) - 15], 18) ^
                                     (w[static_cast<std::size_t>(t) - 15] >> 3);
            const std::uint32_t s1 = rotr(w[static_cast<std::size_t>(t) - 2], 17) ^
                                     rotr(w[static_cast<std::size_t>(t) - 2], 19) ^
                                     (w[static_cast<std::size_t>(t) - 2] >> 10);
            w[static_cast<std::size_t>(t)] =
                w[static_cast<std::size_t>(t) - 16] + s0 + w[static_cast<std::size_t>(t) - 7] + s1;
        }

        std::uint32_t a = h[0];
        std::uint32_t b = h[1];
        std::uint32_t c = h[2];
        std::uint32_t d = h[3];
        std::uint32_t e = h[4];
        std::uint32_t f = h[5];
        std::uint32_t g = h[6];
        std::uint32_t hh = h[7];
        for (int t = 0; t < 64; ++t) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + s1 + ch +
                                        kRoundConstants[static_cast<std::size_t>(t)] +
                                        w[static_cast<std::size_t>(t)];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    std::vector<std::uint8_t> digest(32);
    for (int i = 0; i < 8; ++i) {
        digest[static_cast<std::size_t>(i) * 4 + 0] =
            static_cast<std::uint8_t>((h[static_cast<std::size_t>(i)] >> 24) & 0xFFU);
        digest[static_cast<std::size_t>(i) * 4 + 1] =
            static_cast<std::uint8_t>((h[static_cast<std::size_t>(i)] >> 16) & 0xFFU);
        digest[static_cast<std::size_t>(i) * 4 + 2] =
            static_cast<std::uint8_t>((h[static_cast<std::size_t>(i)] >> 8) & 0xFFU);
        digest[static_cast<std::size_t>(i) * 4 + 3] =
            static_cast<std::uint8_t>(h[static_cast<std::size_t>(i)] & 0xFFU);
    }
    return digest;
}

std::string sha256_hex(const std::uint8_t* data, std::size_t len) {
    const std::vector<std::uint8_t> digest = sha256(data, len);
    std::string out;
    out.reserve(64);
    char buf[3];
    for (std::uint8_t byte : digest) {
        std::snprintf(buf, sizeof buf, "%02x", byte);
        out += buf;
    }
    return out;
}

std::string sha256_hex(const std::vector<std::uint8_t>& data) {
    return sha256_hex(data.data(), data.size());
}

std::string sha256_hex(const std::string& data) {
    return sha256_hex(std::vector<std::uint8_t>(data.begin(), data.end()));
}

}  // namespace fabsim

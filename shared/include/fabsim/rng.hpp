// FabSim-Lab shared: a deterministic, reproducible random number generator.
//
// Why not <random>: the C++ standard specifies the *engines* (mt19937_64 is
// bit-reproducible) but NOT the distributions. std::normal_distribution is
// free to use any algorithm, and libstdc++, libc++ and MSVC genuinely differ.
// A simulation whose telemetry changes when you change compiler cannot support
// the regression tests or the "same seed reproduces the run" guarantee that
// FabSim-Lab makes, so both the engine and the distributions are specified
// here.
//
// Engine: xoshiro256++ 1.0 (Blackman & Vigna, public domain), seeded through
// SplitMix64. Chosen over mt19937_64 for a 256-bit state instead of 2.5 KiB,
// which matters because every simulated sensor owns its own stream.
//
// Stream separation: each subsystem derives its own generator with
// Rng::derive(label), hashing the label into the seed. This means adding a new
// sensor does not perturb the number sequence any existing sensor sees -- a
// property that keeps regression baselines stable as the simulation grows.

#ifndef FABSIM_RNG_HPP
#define FABSIM_RNG_HPP

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace fabsim {

// 64-bit mixing function, used for seeding and for label hashing.
inline std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// FNV-1a over the label, so a stream name maps to a stable 64-bit offset.
inline std::uint64_t hash_label(std::string_view label) {
    std::uint64_t h = 0xCBF29CE484222325ULL;
    for (char ch : label) {
        h ^= static_cast<unsigned char>(ch);
        h *= 0x100000001B3ULL;
    }
    return h;
}

class Rng {
public:
    explicit Rng(std::uint64_t seed = 0x5EED5EED5EED5EEDULL) { reseed(seed); }

    void reseed(std::uint64_t seed) {
        seed_ = seed;
        std::uint64_t sm = seed;
        for (auto& w : s_)
            w = splitmix64(sm);
        has_spare_normal_ = false;
        spare_normal_ = 0.0;
    }

    std::uint64_t seed() const { return seed_; }

    // A generator for an independent named stream of this run. Deterministic:
    // the same (seed, label) pair always yields the same sequence.
    Rng derive(std::string_view label) const { return Rng(seed_ ^ hash_label(label)); }

    std::uint64_t next_u64() {
        const std::uint64_t result = rotl(s_[0] + s_[3], 23) + s_[0];
        const std::uint64_t t = s_[1] << 17;
        s_[2] ^= s_[0];
        s_[3] ^= s_[1];
        s_[1] ^= s_[2];
        s_[0] ^= s_[3];
        s_[2] ^= t;
        s_[3] = rotl(s_[3], 45);
        return result;
    }

    // Uniform in [0, 1). Uses the top 53 bits, which is the full mantissa.
    double uniform() { return static_cast<double>(next_u64() >> 11) * 0x1.0p-53; }

    double uniform(double lo, double hi) { return lo + (hi - lo) * uniform(); }

    // Uniform integer in [lo, hi], inclusive. Rejection-sampled so the
    // distribution is exactly uniform rather than modulo-biased.
    std::int64_t uniform_int(std::int64_t lo, std::int64_t hi) {
        if (hi <= lo) return lo;
        const std::uint64_t span = static_cast<std::uint64_t>(hi - lo) + 1ULL;
        if (span == 0) return static_cast<std::int64_t>(next_u64());  // full range
        const std::uint64_t limit = UINT64_MAX - (UINT64_MAX % span);
        std::uint64_t r;
        do {
            r = next_u64();
        } while (r >= limit);
        return lo + static_cast<std::int64_t>(r % span);
    }

    bool bernoulli(double p) { return uniform() < p; }

    // Standard normal via the polar (Marsaglia) form of Box-Muller. Generates
    // two deviates per pair of accepted uniforms; the spare is cached.
    double normal() {
        if (has_spare_normal_) {
            has_spare_normal_ = false;
            return spare_normal_;
        }
        double u, v, s;
        do {
            u = 2.0 * uniform() - 1.0;
            v = 2.0 * uniform() - 1.0;
            s = u * u + v * v;
        } while (s >= 1.0 || s == 0.0);
        const double f = std::sqrt(-2.0 * std::log(s) / s);
        spare_normal_ = v * f;
        has_spare_normal_ = true;
        return u * f;
    }

    double normal(double mean, double stddev) { return mean + stddev * normal(); }

    // Exponential with the given rate (events per unit time). Used for
    // Poisson-style arrival and fault processes.
    double exponential(double rate) {
        if (rate <= 0.0) return 0.0;
        // 1 - uniform() avoids log(0) since uniform() can return exactly 0.
        return -std::log(1.0 - uniform()) / rate;
    }

private:
    static std::uint64_t rotl(std::uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

    std::uint64_t seed_ = 0;
    std::uint64_t s_[4] = {0, 0, 0, 0};
    bool has_spare_normal_ = false;
    double spare_normal_ = 0.0;
};

}  // namespace fabsim

#endif  // FABSIM_RNG_HPP

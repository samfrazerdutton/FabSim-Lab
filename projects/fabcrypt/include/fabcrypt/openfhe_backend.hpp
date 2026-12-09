// FabCrypt: the genuine CKKS backend, via OpenFHE.
//
// IMPORTANT ENVIRONMENT FINDING, discovered while reading
// GPU-Resident-Library's own CPU-baseline benchmark
// (bench/bench_aggregation_openfhe_cpu_baseline.cpp, read but not modified, per the project's
// authorization boundary): this machine's OpenFHE build is silently GPU-shadow-accelerated by an
// external dependency unless OPENFHE_GPU=0 is set in the environment before the crypto context is
// created. Without it, a backend claiming "openfhe_cpu" in
// encrypted_analytics_request.schema.json's `scheme.backend` field could actually be running on the
// GPU -- exactly the kind of unlabelled claim this project's engineering standard forbids.
// OpenfheBackend's constructor sets this itself, unconditionally, so the claim in the schema is
// true regardless of what the calling process's environment already has set.
//
// This is a *different* CKKS implementation from GPU-Resident-Library's own
// (different secret distribution, noise sampling, internal optimizations) --
// used here because it is the one with a genuine high-level encrypt/add/
// decrypt API; GPU-Resident-Library's own headers (ckks_ops.h, keyswitch.h,
// ntt.h, ...) are device-resident kernel primitives one level below that,
// meant to be driven by a context like this one, not a replacement for it.
// See ROADMAP.md and docs/DESIGN_DECISIONS for why wiring those kernels in
// is deferred rather than attempted here.

#ifndef FABCRYPT_OPENFHE_BACKEND_HPP
#define FABCRYPT_OPENFHE_BACKEND_HPP

#include "fabcrypt/backend.hpp"
#include "fabsim/config.hpp"

namespace fabcrypt {

struct OpenfheConfig {
    std::int64_t ring_dimension = 8192;
    std::int64_t scaling_bits = 45;
    std::int64_t slot_count = 8;  // must be <= ring_dimension / 2
    // 0: unweighted sum only (multiply_plain() throws). 1: weighted
    // aggregation (one EvalMult by a public plaintext scalar) is available.
    std::int64_t multiplicative_depth = 0;

    static OpenfheConfig from_config(const fabsim::Config& cfg);
};

class OpenfheBackend final : public CkksBackend {
public:
    explicit OpenfheBackend(OpenfheConfig cfg);
    ~OpenfheBackend() override;

    const std::string& name() const override { return name_; }
    SchemeParams scheme_params() const override;

    Ciphertext encrypt(const std::vector<double>& values) const override;
    Ciphertext add(const Ciphertext& a, const Ciphertext& b) const override;
    Ciphertext multiply_plain(const Ciphertext& a, double scalar) const override;
    std::vector<double> decrypt(const Ciphertext& c, std::size_t slot_count) const override;
    std::vector<std::uint8_t> serialize(const Ciphertext& c) const override;
    Ciphertext deserialize(const std::vector<std::uint8_t>& bytes) const override;

private:
    void require_own(const Ciphertext& c, const char* who) const;

    OpenfheConfig cfg_;
    std::string name_ = "openfhe_cpu";
    struct Impl;
    std::shared_ptr<Impl> impl_;  // pimpl: keeps OpenFHE types out of this header
};

}  // namespace fabcrypt

#endif  // FABCRYPT_OPENFHE_BACKEND_HPP

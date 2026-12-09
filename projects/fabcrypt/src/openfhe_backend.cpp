#include "fabcrypt/openfhe_backend.hpp"

#include <cstdlib>
#include <sstream>
#include <stdexcept>

#include "ciphertext-ser.h"
#include "cryptocontext-ser.h"
#include "openfhe.h"
#include "scheme/ckksrns/ckksrns-ser.h"

using namespace lbcrypto;

namespace fabcrypt {

OpenfheConfig OpenfheConfig::from_config(const fabsim::Config& cfg) {
    OpenfheConfig c;
    c.ring_dimension = cfg.integer("ring_dimension", c.ring_dimension);
    c.scaling_bits = cfg.integer("scaling_bits", c.scaling_bits);
    c.slot_count = cfg.integer("slot_count", c.slot_count);
    c.multiplicative_depth = cfg.integer("multiplicative_depth", c.multiplicative_depth);
    if (c.ring_dimension < 2 || c.slot_count < 1 || c.slot_count > c.ring_dimension / 2) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): slot_count must be 1..ring_dimension/2");
    }
    if (c.scaling_bits < 1 || c.multiplicative_depth < 0) {
        throw fabsim::ConfigError(
            "config (" + cfg.origin() +
            "): scaling_bits must be positive, multiplicative_depth non-negative");
    }
    return c;
}

namespace {

// OpenFHE's CKKS batch size must be 0 (full packing) or a power of two; a
// metric count like 3 or 5 is neither. We ask OpenFHE to pack into the
// smallest power-of-two batch that holds slot_count values -- encrypt/decrypt
// still only read/write the first slot_count slots, so this is purely an
// internal encoding detail, invisible to callers.
std::uint32_t next_pow2_batch_size(std::int64_t slot_count) {
    std::uint32_t p = 1;
    while (p < static_cast<std::uint32_t>(slot_count))
        p <<= 1;
    return p;
}

// Each ciphertext handle also carries a pointer back to the context that
// produced it, so require_own() below can tell "a ciphertext from a
// different OpenfheBackend instance" (same scheme, different keys --
// decrypting it would not throw inside OpenFHE, it would just silently
// return noise) apart from "a ciphertext genuinely from this backend".
struct OpenfheCiphertext {
    lbcrypto::Ciphertext<DCRTPoly> ct;  // qualified: fabcrypt::Ciphertext (this file's own
                                        // class, not a template) would otherwise shadow it
    const void* context_tag = nullptr;
};

}  // namespace

struct OpenfheBackend::Impl {
    CryptoContext<DCRTPoly> cc;
    KeyPair<DCRTPoly> kp;
};

OpenfheBackend::OpenfheBackend(OpenfheConfig cfg) : cfg_(cfg), impl_(std::make_shared<Impl>()) {
    // Set unconditionally, every construction: see this header's own
    // top-of-file note. A caller's environment is not trusted to already
    // have this right.
    setenv("OPENFHE_GPU", "0", 1);

    CCParams<CryptoContextCKKSRNS> params;
    params.SetMultiplicativeDepth(static_cast<uint32_t>(cfg_.multiplicative_depth));
    params.SetScalingModSize(static_cast<uint32_t>(cfg_.scaling_bits));
    params.SetRingDim(static_cast<uint32_t>(cfg_.ring_dimension));
    params.SetBatchSize(next_pow2_batch_size(cfg_.slot_count));

    impl_->cc = GenCryptoContext(params);
    impl_->cc->Enable(PKE);
    impl_->cc->Enable(KEYSWITCH);
    impl_->cc->Enable(LEVELEDSHE);
    impl_->kp = impl_->cc->KeyGen();
    if (cfg_.multiplicative_depth >= 1) {
        impl_->cc->EvalMultKeyGen(impl_->kp.secretKey);
    }
}

OpenfheBackend::~OpenfheBackend() = default;

SchemeParams OpenfheBackend::scheme_params() const {
    SchemeParams p;
    p.backend = name_;
    p.ring_dimension = cfg_.ring_dimension;
    p.scaling_bits = cfg_.scaling_bits;
    p.multiplicative_depth = cfg_.multiplicative_depth;
    return p;
}

void OpenfheBackend::require_own(const Ciphertext& c, const char* who) const {
    if (c.backend_tag() != name_) {
        throw std::invalid_argument(std::string("fabcrypt::OpenfheBackend::") + who +
                                    ": ciphertext is from backend '" + c.backend_tag() +
                                    "', not '" + name_ + "'");
    }
    if (c.as<OpenfheCiphertext>().context_tag != impl_.get()) {
        throw std::invalid_argument(std::string("fabcrypt::OpenfheBackend::") + who +
                                    ": ciphertext was produced by a different OpenfheBackend "
                                    "instance (different keys) -- cannot be combined or decrypted "
                                    "with this one's keys");
    }
}

Ciphertext OpenfheBackend::encrypt(const std::vector<double>& values) const {
    if (values.size() > static_cast<std::size_t>(cfg_.slot_count)) {
        throw std::invalid_argument("fabcrypt::OpenfheBackend::encrypt: more values than slots");
    }
    auto pt = impl_->cc->MakeCKKSPackedPlaintext(values);
    auto ct = impl_->cc->Encrypt(impl_->kp.publicKey, pt);
    auto inner = std::make_shared<OpenfheCiphertext>();
    inner->ct = ct;
    inner->context_tag = impl_.get();
    return Ciphertext(name_, inner);
}

Ciphertext OpenfheBackend::add(const Ciphertext& a, const Ciphertext& b) const {
    require_own(a, "add");
    require_own(b, "add");
    auto sum = impl_->cc->EvalAdd(a.as<OpenfheCiphertext>().ct, b.as<OpenfheCiphertext>().ct);
    auto inner = std::make_shared<OpenfheCiphertext>();
    inner->ct = sum;
    inner->context_tag = impl_.get();
    return Ciphertext(name_, inner);
}

Ciphertext OpenfheBackend::multiply_plain(const Ciphertext& a, double scalar) const {
    if (cfg_.multiplicative_depth < 1) {
        throw std::invalid_argument(
            "fabcrypt::OpenfheBackend::multiply_plain: this backend was built with "
            "multiplicative_depth=0; weighted aggregation needs at least depth 1");
    }
    require_own(a, "multiply_plain");
    const auto& ct = a.as<OpenfheCiphertext>().ct;
    std::vector<double> scalar_slots(static_cast<std::size_t>(cfg_.slot_count), scalar);
    auto pt = impl_->cc->MakeCKKSPackedPlaintext(scalar_slots);
    auto product = impl_->cc->EvalMult(ct, pt);
    auto inner = std::make_shared<OpenfheCiphertext>();
    inner->ct = product;
    inner->context_tag = impl_.get();
    return Ciphertext(name_, inner);
}

std::vector<double> OpenfheBackend::decrypt(const Ciphertext& c, std::size_t slot_count) const {
    require_own(c, "decrypt");
    Plaintext pt_out;
    impl_->cc->Decrypt(impl_->kp.secretKey, c.as<OpenfheCiphertext>().ct, &pt_out);
    pt_out->SetLength(slot_count);
    const auto packed = pt_out->GetCKKSPackedValue();
    std::vector<double> out(slot_count);
    for (std::size_t i = 0; i < slot_count; ++i)
        out[i] = packed[i].real();
    return out;
}

std::vector<std::uint8_t> OpenfheBackend::serialize(const Ciphertext& c) const {
    require_own(c, "serialize");
    std::ostringstream oss;
    Serial::Serialize(c.as<OpenfheCiphertext>().ct, oss, SerType::BINARY);
    const std::string s = oss.str();
    return std::vector<std::uint8_t>(s.begin(), s.end());
}

Ciphertext OpenfheBackend::deserialize(const std::vector<std::uint8_t>& bytes) const {
    std::istringstream iss(std::string(bytes.begin(), bytes.end()));
    lbcrypto::Ciphertext<DCRTPoly> ct;
    Serial::Deserialize(ct, iss, SerType::BINARY);
    auto inner = std::make_shared<OpenfheCiphertext>();
    inner->ct = ct;
    inner->context_tag = impl_.get();
    return Ciphertext(name_, inner);
}

}  // namespace fabcrypt

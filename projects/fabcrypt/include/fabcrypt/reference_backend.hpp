// FabCrypt: the reference backend. NOT ENCRYPTION.
//
// Every "ciphertext" this backend produces is a plain std::vector<double>
// wrapped in a handle -- the actual values, in the clear, in memory and in
// its serialized bytes. It exists for exactly one purpose: giving a test a
// second, trivially-correct implementation of the same interface to compare
// against, without needing a second real CKKS library. It must never be
// reachable from a code path that claims privacy, and `name()` returns
// "reference_cpu" specifically so that claim is checkable mechanically --
// `encrypted_analytics_request.schema.json`'s `scheme.backend` field records
// which backend produced a request, and nothing in this codebase treats
// "reference_cpu" as anything other than what it is.

#ifndef FABCRYPT_REFERENCE_BACKEND_HPP
#define FABCRYPT_REFERENCE_BACKEND_HPP

#include "fabcrypt/backend.hpp"

namespace fabcrypt {

class ReferenceBackend final : public CkksBackend {
public:
    explicit ReferenceBackend(std::int64_t slot_count) : slot_count_(slot_count) {}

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

    std::int64_t slot_count_;
    std::string name_ = "reference_cpu";
};

}  // namespace fabcrypt

#endif  // FABCRYPT_REFERENCE_BACKEND_HPP

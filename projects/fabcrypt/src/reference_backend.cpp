#include "fabcrypt/reference_backend.hpp"

#include <cstring>
#include <stdexcept>

namespace fabcrypt {

namespace {

struct PlainHandle {
    std::vector<double> values;  // the real values, in the clear -- see this file's header
};

}  // namespace

SchemeParams ReferenceBackend::scheme_params() const {
    SchemeParams p;
    p.backend = name_;
    p.ring_dimension = 0;  // not a real scheme: there is no ring
    p.scaling_bits = 0;
    p.multiplicative_depth =
        1000000;  // "multiplying by a constant" is free when nothing is encrypted
    return p;
}

void ReferenceBackend::require_own(const Ciphertext& c, const char* who) const {
    if (c.backend_tag() != name_) {
        throw std::invalid_argument(std::string("fabcrypt::ReferenceBackend::") + who +
                                    ": handle is from backend '" + c.backend_tag() + "', not '" +
                                    name_ + "'");
    }
}

Ciphertext ReferenceBackend::encrypt(const std::vector<double>& values) const {
    if (static_cast<std::int64_t>(values.size()) > slot_count_) {
        throw std::invalid_argument("fabcrypt::ReferenceBackend::encrypt: more values than slots");
    }
    auto inner = std::make_shared<PlainHandle>();
    inner->values = values;
    inner->values.resize(static_cast<std::size_t>(slot_count_), 0.0);
    return Ciphertext(name_, inner);
}

Ciphertext ReferenceBackend::add(const Ciphertext& a, const Ciphertext& b) const {
    require_own(a, "add");
    require_own(b, "add");
    const auto& va = a.as<PlainHandle>().values;
    const auto& vb = b.as<PlainHandle>().values;
    auto inner = std::make_shared<PlainHandle>();
    inner->values.resize(va.size());
    for (std::size_t i = 0; i < va.size(); ++i)
        inner->values[i] = va[i] + vb[i];
    return Ciphertext(name_, inner);
}

Ciphertext ReferenceBackend::multiply_plain(const Ciphertext& a, double scalar) const {
    require_own(a, "multiply_plain");
    const auto& va = a.as<PlainHandle>().values;
    auto inner = std::make_shared<PlainHandle>();
    inner->values.resize(va.size());
    for (std::size_t i = 0; i < va.size(); ++i)
        inner->values[i] = va[i] * scalar;
    return Ciphertext(name_, inner);
}

std::vector<double> ReferenceBackend::decrypt(const Ciphertext& c, std::size_t slot_count) const {
    require_own(c, "decrypt");
    const auto& v = c.as<PlainHandle>().values;
    return std::vector<double>(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(slot_count));
}

std::vector<std::uint8_t> ReferenceBackend::serialize(const Ciphertext& c) const {
    require_own(c, "serialize");
    const auto& v = c.as<PlainHandle>().values;
    std::vector<std::uint8_t> bytes(v.size() * sizeof(double));
    std::memcpy(bytes.data(), v.data(), bytes.size());
    return bytes;
}

Ciphertext ReferenceBackend::deserialize(const std::vector<std::uint8_t>& bytes) const {
    if (bytes.size() % sizeof(double) != 0) {
        throw std::invalid_argument(
            "fabcrypt::ReferenceBackend::deserialize: malformed byte length");
    }
    auto inner = std::make_shared<PlainHandle>();
    inner->values.resize(bytes.size() / sizeof(double));
    std::memcpy(inner->values.data(), bytes.data(), bytes.size());
    return Ciphertext(name_, inner);
}

}  // namespace fabcrypt

// FabCrypt: the CKKS backend interface.
//
// EDUCATIONAL SIMULATOR. This models the *software architecture* of a
// cross-facility encrypted-aggregation pipeline so that architecture can be
// studied. See docs/THREAT_MODEL.md for exactly what it does and does not
// protect against -- "we used homomorphic encryption" is not, by itself, a
// privacy guarantee, and this file does not claim it is.
//
// Two real implementations exist:
//   * OpenfheBackend  -- genuine CKKS via OpenFHE, CPU-only (see its own
//                        header for why "CPU-only" needed an explicit,
//                        non-obvious opt-out this session discovered).
//   * ReferenceBackend -- plaintext passthrough. NOT encryption. Exists only
//                        so a test can compare an encrypted result against
//                        a ground truth without a second, independent CKKS
//                        implementation to disagree with it. Every ciphertext
//                        it produces is loudly, structurally distinguishable
//                        from a real one -- see its own header.
//
// A third backend, GPU-Resident-Library, is detected and interfaced in the
// schema's own `backend` enum but is NOT implemented here -- see
// docs/DESIGN_DECISIONS and ROADMAP.md for why, the same honest-deferral
// pattern WaferVision uses for its CUDA kernels.

#ifndef FABCRYPT_BACKEND_HPP
#define FABCRYPT_BACKEND_HPP

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fabcrypt {

// Opaque handle to one ciphertext. Backend-tagged at construction time so a
// handle produced by one backend can never be silently fed to another --
// add()/decrypt() check the tag and throw rather than doing whatever the
// underlying library happens to do with a foreign representation.
class Ciphertext {
public:
    Ciphertext() = default;
    Ciphertext(std::string backend_tag, std::shared_ptr<void> impl)
          : backend_tag_(std::move(backend_tag)), impl_(std::move(impl)) {}

    bool valid() const { return impl_ != nullptr; }
    const std::string& backend_tag() const { return backend_tag_; }

    // For a backend's own use: the concrete type is known only to the
    // backend that created this handle.
    template <typename T>
    const T& as() const {
        return *static_cast<const T*>(impl_.get());
    }

private:
    std::string backend_tag_;
    std::shared_ptr<void> impl_;
};

// What a request's `scheme` object needs, independent of which backend
// produced it -- matches encrypted_analytics_request.schema.json's scheme
// fields exactly.
struct SchemeParams {
    std::string backend;  // openfhe_cpu | gpu_resident_library | reference_cpu
    std::int64_t ring_dimension = 0;
    std::int64_t scaling_bits = 0;
    std::int64_t multiplicative_depth = 0;
};

class CkksBackend {
public:
    virtual ~CkksBackend() = default;

    // "openfhe_cpu" | "gpu_resident_library" | "reference_cpu" -- must match
    // one of encrypted_analytics_request.schema.json's enum values exactly.
    virtual const std::string& name() const = 0;

    virtual SchemeParams scheme_params() const = 0;

    // Packs values into the scheme's slots and encrypts under this backend's
    // public key. values.size() must not exceed the backend's slot count.
    virtual Ciphertext encrypt(const std::vector<double>& values) const = 0;

    // Homomorphic addition. Both ciphertexts must come from this same
    // backend instance (same keys, same parameters) -- throws
    // std::invalid_argument otherwise, never silently produces a result
    // from mismatched ciphertexts.
    virtual Ciphertext add(const Ciphertext& a, const Ciphertext& b) const = 0;

    // Multiplies by a public plaintext scalar (e.g. a facility's wafer-count
    // weight). Consumes one level of multiplicative depth; the backend's
    // scheme_params().multiplicative_depth must be >= 1 for this to be
    // callable, checked and thrown on at construction, not here.
    virtual Ciphertext multiply_plain(const Ciphertext& a, double scalar) const = 0;

    // Decrypts and unpacks slot_count values. Requires the secret key, which
    // only the "authorized evaluator" role holds -- see docs/THREAT_MODEL.md.
    // A ciphertext encrypted under a different key/context than this
    // backend's own throws rather than returning garbage.
    virtual std::vector<double> decrypt(const Ciphertext& c, std::size_t slot_count) const = 0;

    // Serializes to bytes a Facility can write to a file
    // (encrypted_analytics_request.schema.json's ciphertext.encoding ==
    // "raw_file") and an Aggregator can read back, independent of process.
    virtual std::vector<std::uint8_t> serialize(const Ciphertext& c) const = 0;
    virtual Ciphertext deserialize(const std::vector<std::uint8_t>& bytes) const = 0;
};

}  // namespace fabcrypt

#endif  // FABCRYPT_BACKEND_HPP

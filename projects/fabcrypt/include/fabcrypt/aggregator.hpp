// FabCrypt: the analytics service. Combines several facilities'
// contributions into one aggregate ciphertext, entirely on ciphertexts --
// it never calls decrypt() (there is no `decrypt` call anywhere in this
// class), modeling the "honest-but-curious" role: it can see everything
// the schema allows to be in the clear (metric names, slot count, weights,
// scheme parameters, request routing) and nothing of the actual values.
//
// Key-custody separation in this single-process simulation is enforced by
// which class calls which backend method, not by a process boundary -- see
// docs/THREAT_MODEL.md for what that does and does not mean for a real
// deployment, where the Aggregator process would genuinely never hold or
// have access to the secret key at all.

#ifndef FABCRYPT_AGGREGATOR_HPP
#define FABCRYPT_AGGREGATOR_HPP

#include "fabcrypt/backend.hpp"
#include "fabsim/events.hpp"

namespace fabcrypt {

class Aggregator {
public:
    explicit Aggregator(const CkksBackend& backend) : backend_(backend) {}

    // All `requests` must share request_id, scheme and metric_names/slot_count
    // -- checked explicitly and rejected with std::invalid_argument naming
    // the mismatch, never silently aggregating incompatible contributions.
    // Each request's ciphertext is read from its own `ciphertext.path` and
    // deserialized through this aggregator's backend. A request carrying a
    // `weight` is multiplied by it (multiply_plain) before summing, which
    // needs the backend's scheme to allow multiplicative_depth >= 1.
    Ciphertext aggregate(
        const std::vector<fabsim::EncryptedAnalyticsRequestPayload>& requests) const;

private:
    const CkksBackend& backend_;
};

}  // namespace fabcrypt

#endif  // FABCRYPT_AGGREGATOR_HPP

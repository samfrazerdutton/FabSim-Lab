// FabCrypt: a simulated facility. Holds only the CKKS public key (via the
// backend reference) -- never the secret key. Encrypts its own
// defect.statistics metrics and writes an encrypted_analytics_request.
//
// This is the "honest-but-curious analytics service" model's other half:
// what a facility does is encrypt-then-send, nothing more. See
// docs/THREAT_MODEL.md for what that does and does not protect.

#ifndef FABCRYPT_FACILITY_HPP
#define FABCRYPT_FACILITY_HPP

#include "fabcrypt/backend.hpp"
#include "fabsim/events.hpp"

namespace fabcrypt {

class Facility {
public:
    Facility(std::string facility_id, const CkksBackend& backend)
          : facility_id_(std::move(facility_id)), backend_(backend) {}

    const std::string& facility_id() const { return facility_id_; }

    // Encrypts `values` (in `metric_names` order) and writes the ciphertext
    // to `ciphertext_path`. Returns the request payload ready to publish as
    // an analytics.encrypted_request event -- request_id is shared across
    // every facility contributing to the same aggregate, so the Aggregator
    // can group them. weight, if given, is public by construction (the
    // schema's own field description): the analytics service must know it
    // to compute a weighted aggregate, so it is never part of what gets
    // encrypted.
    fabsim::EncryptedAnalyticsRequestPayload build_request(
        const std::string& request_id, const std::vector<std::string>& metric_names,
        const std::vector<double>& values, const std::string& ciphertext_path,
        const double* weight = nullptr) const;

private:
    std::string facility_id_;
    const CkksBackend& backend_;
};

}  // namespace fabcrypt

#endif  // FABCRYPT_FACILITY_HPP

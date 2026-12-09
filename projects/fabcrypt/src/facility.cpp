#include "fabcrypt/facility.hpp"

#include <cstdio>
#include <stdexcept>

#include "fabsim/sha256.hpp"

namespace fabcrypt {

namespace {

[[noreturn]] void io_error(const std::string& path) {
    throw std::runtime_error("fabcrypt::Facility: cannot write ciphertext to '" + path + "'");
}

void write_bytes(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) io_error(path);
    const std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), f);
    const bool write_ok = (written == bytes.size());
    const bool close_ok = (std::fclose(f) == 0);
    if (!write_ok || !close_ok) io_error(path);
}

}  // namespace

fabsim::EncryptedAnalyticsRequestPayload Facility::build_request(
    const std::string& request_id, const std::vector<std::string>& metric_names,
    const std::vector<double>& values, const std::string& ciphertext_path,
    const double* weight) const {
    if (values.size() != metric_names.size()) {
        throw std::invalid_argument(
            "fabcrypt::Facility::build_request: values.size() must match "
            "metric_names.size()");
    }

    const Ciphertext ct = backend_.encrypt(values);
    const std::vector<std::uint8_t> bytes = backend_.serialize(ct);
    write_bytes(ciphertext_path, bytes);

    const SchemeParams scheme = backend_.scheme_params();

    fabsim::EncryptedAnalyticsRequestPayload payload;
    payload.request_id = request_id;
    payload.scheme.backend = scheme.backend;
    payload.scheme.ring_dimension = scheme.ring_dimension;
    payload.scheme.scaling_bits = scheme.scaling_bits;
    payload.scheme.has_multiplicative_depth = true;
    payload.scheme.multiplicative_depth = scheme.multiplicative_depth;
    payload.metric_names = metric_names;
    payload.slot_count = static_cast<std::int64_t>(values.size());
    payload.ciphertext.encoding = "raw_file";
    payload.ciphertext.path = ciphertext_path;
    payload.ciphertext.bytes_len = static_cast<std::int64_t>(bytes.size());
    payload.ciphertext.digest_sha256 = fabsim::sha256_hex(bytes);
    if (weight != nullptr) {
        payload.has_weight = true;
        payload.weight = *weight;
    }
    return payload;
}

}  // namespace fabcrypt

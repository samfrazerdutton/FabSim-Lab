#include "fabcrypt/aggregator.hpp"

#include <cstdio>
#include <stdexcept>

namespace fabcrypt {

namespace {

[[noreturn]] void io_error(const std::string& path) {
    throw std::runtime_error("fabcrypt::Aggregator: cannot read ciphertext from '" + path + "'");
}

std::vector<std::uint8_t> read_bytes(const std::string& path, std::int64_t expected_len) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) io_error(path);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(expected_len));
    const std::size_t read_count = std::fread(bytes.data(), 1, bytes.size(), f);
    const bool close_ok = (std::fclose(f) == 0);
    if (read_count != bytes.size() || !close_ok) io_error(path);
    return bytes;
}

}  // namespace

Ciphertext Aggregator::aggregate(
    const std::vector<fabsim::EncryptedAnalyticsRequestPayload>& requests) const {
    if (requests.empty()) {
        throw std::invalid_argument("fabcrypt::Aggregator::aggregate: no requests given");
    }
    const auto& first = requests.front();
    for (const auto& r : requests) {
        if (r.request_id != first.request_id) {
            throw std::invalid_argument("fabcrypt::Aggregator::aggregate: request_id mismatch ('" +
                                        r.request_id + "' vs '" + first.request_id + "')");
        }
        if (r.scheme.backend != first.scheme.backend ||
            r.scheme.ring_dimension != first.scheme.ring_dimension ||
            r.scheme.scaling_bits != first.scheme.scaling_bits) {
            throw std::invalid_argument(
                "fabcrypt::Aggregator::aggregate: scheme mismatch across requests sharing "
                "request_id '" +
                first.request_id + "'");
        }
        if (r.metric_names != first.metric_names || r.slot_count != first.slot_count) {
            throw std::invalid_argument(
                "fabcrypt::Aggregator::aggregate: metric_names/slot_count mismatch across "
                "requests sharing request_id '" +
                first.request_id + "'");
        }
        if (r.ciphertext.encoding != "raw_file") {
            throw std::invalid_argument(
                "fabcrypt::Aggregator::aggregate: only raw_file ciphertext encoding is "
                "supported, got '" +
                r.ciphertext.encoding + "'");
        }
    }

    Ciphertext acc;
    for (const auto& r : requests) {
        const std::vector<std::uint8_t> bytes =
            read_bytes(r.ciphertext.path, r.ciphertext.bytes_len);
        Ciphertext ct = backend_.deserialize(bytes);
        if (r.has_weight) ct = backend_.multiply_plain(ct, r.weight);
        acc = acc.valid() ? backend_.add(acc, ct) : ct;
    }
    return acc;
}

}  // namespace fabcrypt

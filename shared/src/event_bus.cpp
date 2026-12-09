#include "fabsim/event_bus.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace fabsim {

NdjsonFileSink::NdjsonFileSink(const std::string& path, bool truncate) : path_(path) {
    std::ios::openmode mode = std::ios::out;
    mode |= truncate ? std::ios::trunc : std::ios::app;
    out_.open(path, mode);
    if (!out_) {
        throw std::runtime_error("NdjsonFileSink: cannot open '" + path + "' for writing");
    }
}

NdjsonFileSink::~NdjsonFileSink() {
    // Best-effort flush; a throwing destructor would be worse than a lost tail.
    try {
        if (out_) out_.flush();
    } catch (...) {
    }
}

void NdjsonFileSink::write(const Envelope& e) {
    out_ << e.to_ndjson_line() << '\n';
    if (!out_) {
        throw std::runtime_error("NdjsonFileSink: write failed on '" + path_ + "'");
    }
    ++written_;
}

void NdjsonFileSink::flush() {
    out_.flush();
}

void InMemorySink::write(const Envelope& e) {
    if (capacity_ != 0 && events_.size() >= capacity_) {
        // Drop-oldest. erase() on a vector is O(n), but this sink's capacity is
        // a few thousand entries at most and it keeps the storage contiguous
        // for the dashboard, which serializes the whole buffer on request.
        events_.erase(events_.begin());
        ++dropped_;
    }
    events_.push_back(e);
}

void InMemorySink::clear() {
    events_.clear();
    dropped_ = 0;
}

void EventBus::add_sink(std::shared_ptr<EventSink> sink) {
    if (!sink) throw std::invalid_argument("EventBus::add_sink: null sink");
    std::lock_guard<std::mutex> lock(mu_);
    sinks_.push_back(std::move(sink));
}

std::uint64_t EventBus::subscribe(EventType type, SubscriberFn fn) {
    if (!fn) throw std::invalid_argument("EventBus::subscribe: null callback");
    std::lock_guard<std::mutex> lock(mu_);
    const std::uint64_t id = next_sub_id_++;
    subs_.push_back({id, false, type, std::move(fn)});
    return id;
}

std::uint64_t EventBus::subscribe_all(SubscriberFn fn) {
    if (!fn) throw std::invalid_argument("EventBus::subscribe_all: null callback");
    std::lock_guard<std::mutex> lock(mu_);
    const std::uint64_t id = next_sub_id_++;
    subs_.push_back({id, true, EventType::EquipmentTelemetry, std::move(fn)});
    return id;
}

bool EventBus::unsubscribe(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = std::find_if(subs_.begin(), subs_.end(),
                           [id](const Subscription& s) { return s.id == id; });
    if (it == subs_.end()) return false;
    subs_.erase(it);
    return true;
}

void EventBus::publish(const Envelope& e) {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& sink : sinks_) {
        sink->write(e);  // a failing sink is a real error and propagates
    }
    for (auto& sub : subs_) {
        if (!sub.all && sub.type != e.event_type) continue;
        try {
            sub.fn(e);
        } catch (...) {
            // One broken consumer must not stop the simulation or starve the
            // other subscribers. The count is observable so tests can assert
            // it stayed at zero.
            ++subscriber_errors_;
        }
    }
    ++published_;
}

void EventBus::flush() {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& sink : sinks_)
        sink->flush();
}

std::int64_t EventBus::published() const {
    std::lock_guard<std::mutex> lock(mu_);
    return published_;
}

std::int64_t EventBus::subscriber_errors() const {
    std::lock_guard<std::mutex> lock(mu_);
    return subscriber_errors_;
}

Publisher::Publisher(EventBus& bus, std::string producer, std::string facility_id,
                     std::uint64_t run_seed)
      : bus_(bus),
        producer_(std::move(producer)),
        facility_id_(std::move(facility_id)),
        run_seed_(run_seed) {
    if (producer_.empty())
        throw std::invalid_argument("Publisher: producer name must not be empty");
    if (!is_valid_identifier(facility_id_)) {
        throw std::invalid_argument("Publisher: facility_id '" + facility_id_ +
                                    "' is not a valid identifier");
    }
}

void Publisher::publish(EventType type, double sim_time_s, const std::string& equipment_id,
                        const Json& payload) {
    Envelope e;
    e.schema_version = kSchemaVersion;
    e.event_type = type;
    e.sequence = sequence_++;
    e.event_id = derive_event_id(run_seed_, producer_, e.sequence);
    e.timestamp_utc = utc_timestamp_now();
    e.sim_time_s = sim_time_s;
    e.facility_id = facility_id_;
    e.equipment_id = equipment_id;
    e.producer = producer_;
    e.payload = payload;
    bus_.publish(e);
}

NdjsonFileReader::NdjsonFileReader(const std::string& path) : path_(path), in_(path) {
    if (!in_) throw std::runtime_error("NdjsonFileReader: cannot open '" + path + "'");
}

bool NdjsonFileReader::next(Envelope& out) {
    std::string line;
    while (std::getline(in_, line)) {
        ++line_no_;
        // Tolerate CRLF logs produced on Windows and read on Linux.
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        try {
            out = Envelope::from_json(Json::parse(line));
        } catch (const std::exception& err) {
            throw std::runtime_error("NdjsonFileReader: " + path_ + ":" + std::to_string(line_no_) +
                                     ": " + err.what());
        }
        return true;
    }
    return false;
}

std::vector<Envelope> read_ndjson_log(const std::string& path) {
    NdjsonFileReader reader(path);
    std::vector<Envelope> out;
    Envelope e;
    while (reader.next(e))
        out.push_back(e);
    return out;
}

}  // namespace fabsim

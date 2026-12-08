// FabSim-Lab shared: the event bus.
//
// Two jobs, deliberately kept separate:
//
//   * Transport  -- EventBus fans an Envelope out to in-process subscribers
//                   and to any number of sinks. This is how FabTwin hands a
//                   wafer to WaferVision inside the integrated demo.
//   * Durability -- NdjsonFileSink appends one JSON object per line. That file
//                   is the replay format, the dashboard's history source, and
//                   the input to FabPredict's offline evaluation.
//
// NDJSON rather than a binary format or a broker: the whole platform must be
// inspectable with `head`, `grep` and `python -m json.tool` by a reviewer who
// has just cloned the repo, and must not require a running service. See
// docs/DESIGN_DECISIONS/0003-ndjson-event-log.md.
//
// Thread safety: EventBus::publish and every sink's write() are serialized by
// an internal mutex, so multiple chamber threads can publish concurrently.
// Subscriber callbacks run on the publishing thread while that lock is held --
// they must be short and must not publish back into the same bus (which would
// deadlock). The integrated pipeline respects this by queueing work instead.

#ifndef FABSIM_EVENT_BUS_HPP
#define FABSIM_EVENT_BUS_HPP

#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "fabsim/events.hpp"

namespace fabsim {

class EventSink {
public:
    virtual ~EventSink() = default;
    virtual void write(const Envelope& e) = 0;
    virtual void flush() {}
    virtual const char* name() const = 0;
};

// Appends compact one-line JSON. Opens in append mode so a run can be resumed
// or several producers can share a log; the caller owns file naming.
class NdjsonFileSink final : public EventSink {
public:
    // Throws std::runtime_error if the path cannot be opened for writing.
    explicit NdjsonFileSink(const std::string& path, bool truncate = true);
    ~NdjsonFileSink() override;

    void write(const Envelope& e) override;
    void flush() override;
    const char* name() const override { return "ndjson_file"; }

    const std::string& path() const { return path_; }
    std::int64_t events_written() const { return written_; }

private:
    std::string path_;
    std::ofstream out_;
    std::int64_t written_ = 0;
};

// Keeps everything in memory. Used by tests and by the dashboard backend's
// bounded history ring.
class InMemorySink final : public EventSink {
public:
    // capacity 0 means unbounded; otherwise the oldest events are dropped.
    explicit InMemorySink(std::size_t capacity = 0) : capacity_(capacity) {}

    void write(const Envelope& e) override;
    const char* name() const override { return "in_memory"; }

    const std::vector<Envelope>& events() const { return events_; }
    std::int64_t dropped() const { return dropped_; }
    void clear();

private:
    std::size_t capacity_;
    std::vector<Envelope> events_;
    std::int64_t dropped_ = 0;
};

using SubscriberFn = std::function<void(const Envelope&)>;

class EventBus {
public:
    EventBus() = default;
    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    void add_sink(std::shared_ptr<EventSink> sink);

    // Subscribe to one event type. Returns a subscription id usable with
    // unsubscribe(). Callbacks run synchronously on the publisher's thread.
    std::uint64_t subscribe(EventType type, SubscriberFn fn);
    // Subscribe to every event type.
    std::uint64_t subscribe_all(SubscriberFn fn);
    bool unsubscribe(std::uint64_t id);

    void publish(const Envelope& e);
    void flush();

    std::int64_t published() const;
    // Count of subscriber callbacks that threw. A throwing subscriber does not
    // stop the publish or the other subscribers, because one broken consumer
    // must not take down the simulation -- but the count is surfaced so a test
    // can assert it is zero.
    std::int64_t subscriber_errors() const;

private:
    struct Subscription {
        std::uint64_t id;
        bool all;
        EventType type;
        SubscriberFn fn;
    };

    mutable std::mutex mu_;
    std::vector<std::shared_ptr<EventSink>> sinks_;
    std::vector<Subscription> subs_;
    std::uint64_t next_sub_id_ = 1;
    std::int64_t published_ = 0;
    std::int64_t subscriber_errors_ = 0;
};

// Stamps the envelope fields a producer should not have to manage by hand:
// schema version, monotonic sequence, derived event id, wall-clock timestamp.
// One Publisher per logical producer, so sequence numbers are per-producer and
// a gap in them means a genuinely dropped event.
class Publisher {
public:
    Publisher(EventBus& bus, std::string producer, std::string facility_id,
              std::uint64_t run_seed);

    // equipment_id may be empty for a facility-level event.
    void publish(EventType type, double sim_time_s, const std::string& equipment_id,
                 const Json& payload);

    const std::string& producer() const { return producer_; }
    std::int64_t sequence() const { return sequence_; }

private:
    EventBus& bus_;
    std::string producer_;
    std::string facility_id_;
    std::uint64_t run_seed_;
    std::int64_t sequence_ = 0;
};

// Reads an NDJSON event log back into Envelopes, for replay and offline
// analysis. Blank lines are skipped; a malformed line throws with its line
// number so a truncated log is diagnosable rather than silently short.
class NdjsonFileReader {
public:
    explicit NdjsonFileReader(const std::string& path);

    // Returns false at end of file.
    bool next(Envelope& out);
    std::int64_t line_number() const { return line_no_; }

private:
    std::string path_;
    std::ifstream in_;
    std::int64_t line_no_ = 0;
};

// Convenience: load an entire log. Fine for the sizes this project produces
// (a long run is single-digit MB); use NdjsonFileReader for streaming.
std::vector<Envelope> read_ndjson_log(const std::string& path);

}  // namespace fabsim

#endif  // FABSIM_EVENT_BUS_HPP

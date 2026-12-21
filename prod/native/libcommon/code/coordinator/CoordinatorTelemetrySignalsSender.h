
#pragma once

#include "LoggerInterface.h"
#include "transport/HttpTransportAsyncInterface.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>

namespace opentelemetry::php::coordinator {

class CoordinatorTelemetrySignalsSender : public transport::HttpTransportAsyncInterface {
public:
    using sendPayload_t = std::function<bool(std::string const &payload)>;

    using queuedMessages_t = std::function<std::size_t()>;

    CoordinatorTelemetrySignalsSender(std::shared_ptr<LoggerInterface> logger, sendPayload_t sendPayload, queuedMessages_t queuedMessages = {})
        : logger_(std::move(logger)), sendPayload_(std::move(sendPayload)), queuedMessages_(std::move(queuedMessages)) {
    }

    ~CoordinatorTelemetrySignalsSender() {
        resetIfForked();
        logDrops(droppedPayloads_.exchange(0)); // the last burst of drops is reported when the process shuts down
    }

    void initializeConnection(std::string endpointUrl, std::size_t endpointHash, std::string contentType, enpointHeaders_t const &endpointHeaders, std::chrono::milliseconds timeout, std::size_t maxRetries, std::chrono::milliseconds retryDelay, opentelemetry::php::transport::HttpEndpointSSLOptions sslOptions) override;
    void enqueue(std::size_t endpointHash, std::span<std::byte> payload, responseCallback_t callback = {}) override;
    void updateRetryDelay(size_t endpointHash, std::chrono::milliseconds retryDelay) override {
    }

private:
    void reportDropsIfDue();
    void logDrops(uint64_t dropped);
    void resetIfForked(); // a forked process starts with the drops it counted itself, not with the ones its parent had not reported yet

    std::shared_ptr<LoggerInterface> logger_;
    sendPayload_t sendPayload_;
    queuedMessages_t queuedMessages_; // how many messages wait in the queue, to tell a full queue from other failures in the report
    // dropped payloads are reported at most once per second, the queue is full during an overload and a log line per payload would add to it
    std::atomic<std::uint64_t> droppedPayloads_{0};
    std::atomic<std::int64_t> lastDropReportMs_{0};
    // The process that claimed the counters and the process they were cleared for. They differ only while the first thread of a forked process clears them,
    // the other threads of that process wait for that (no mutex: one inherited from the parent could stay locked by a thread that does not exist in the child).
    std::atomic<pid_t> claimedPid_{::getpid()};
    std::atomic<pid_t> readyPid_{::getpid()};
};
}

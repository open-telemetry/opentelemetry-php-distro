#include "CoordinatorTelemetrySignalsSender.h"

#include <chrono>
#include "coordinator/CoordinatorSharedDataQueue.h"

#include <functional>
#include <string>

#include "coordinator/proto/CoordinatorCommands.pb.h"

using namespace std::literals;

namespace opentelemetry::php::coordinator {

void CoordinatorTelemetrySignalsSender::initializeConnection(std::string endpointUrl, std::size_t endpointHash, std::string contentType, enpointHeaders_t const &endpointHeaders, std::chrono::milliseconds timeout, std::size_t maxRetries, std::chrono::milliseconds retryDelay, opentelemetry::php::transport::HttpEndpointSSLOptions sslOptions) {

    coordinator::EstablishConnectionCommand command;
    command.set_endpoint_url(std::move(endpointUrl));
    command.set_endpoint_hash(endpointHash);
    command.set_content_type(contentType);
    for (const auto &[key, value] : endpointHeaders) {
        (*command.mutable_endpoint_headers())[key] = value;
    }
    command.set_timeout_ms(timeout.count());
    command.set_max_retries(maxRetries);
    command.set_retry_delay_ms(retryDelay.count());

    command.mutable_ssl_options()->set_insecure_skip_verify(sslOptions.insecureSkipVerify);
    command.mutable_ssl_options()->set_ca_info(sslOptions.caInfo);
    command.mutable_ssl_options()->set_cert(sslOptions.cert);
    command.mutable_ssl_options()->set_cert_key(sslOptions.certKey);
    command.mutable_ssl_options()->set_cert_key_password(sslOptions.certKeyPassword);

    coordinator::CoordinatorCommand coordCommand;
    coordCommand.set_type(coordinator::CoordinatorCommand::ESTABLISH_CONNECTION);
    *coordCommand.mutable_establish_connection() = command;

    std::string serializedCommand;
    if (!coordCommand.SerializeToString(&serializedCommand)) {
        if (logger_) {
            ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorTelemetrySignalsSender: failed to serialize EstablishConnectionCommand");
        }
        return;
    }

    if (!sendPayload_(serializedCommand)) {
        // counted and reported with the other drops, at most once per second: every request can try to establish its connections
        ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorTelemetrySignalsSender: failed to send EstablishConnectionCommand, endpoint hash: {}", endpointHash);
        resetIfForked();
        droppedPayloads_.fetch_add(1, std::memory_order_relaxed);
        reportDropsIfDue();
    }
}

void CoordinatorTelemetrySignalsSender::enqueue(uint64_t endpointHash, std::span<std::byte> payload, responseCallback_t callback) {
    coordinator::SendEndpointPayloadCommand command;
    command.set_endpoint_hash(endpointHash);
    command.set_payload(payload.data(), payload.size());

    coordinator::CoordinatorCommand coordCommand;
    coordCommand.set_type(coordinator::CoordinatorCommand::SEND_ENDPOINT_PAYLOAD);
    *coordCommand.mutable_send_endpoint_payload() = command;

    std::string serializedCommand;
    if (!coordCommand.SerializeToString(&serializedCommand)) {
        if (logger_) {
            ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorSender: failed to serialize SendEndpointDataCommand");
        }
        return;
    }

    resetIfForked();
    if (!sendPayload_(serializedCommand)) {
        droppedPayloads_.fetch_add(1, std::memory_order_relaxed);
        reportDropsIfDue();
    } else if (droppedPayloads_.load(std::memory_order_relaxed) != 0) {
        reportDropsIfDue(); // the drops at the end of a burst are reported by the next payload that goes through
    }
}

void CoordinatorTelemetrySignalsSender::resetIfForked() {
    const pid_t pid = ::getpid();
    if (readyPid_.load(std::memory_order_acquire) == pid) {
        return;
    }
    auto claimed = claimedPid_.load();
    if (claimed != pid && claimedPid_.compare_exchange_strong(claimed, pid)) {
        droppedPayloads_.store(0);
        lastDropReportMs_.store(0);
        readyPid_.store(pid, std::memory_order_release);
        return;
    }
    while (readyPid_.load(std::memory_order_acquire) != pid) {
        std::this_thread::yield();
    }
}

void CoordinatorTelemetrySignalsSender::reportDropsIfDue() {
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto lastReportMs = lastDropReportMs_.load(std::memory_order_relaxed);
    if (nowMs - lastReportMs >= 1000 && lastDropReportMs_.compare_exchange_strong(lastReportMs, nowMs)) {
        logDrops(droppedPayloads_.exchange(0));
    }
}

void CoordinatorTelemetrySignalsSender::logDrops(uint64_t dropped) {
    if (dropped == 0) {
        return;
    }
    const std::string queued = queuedMessages_ ? std::to_string(queuedMessages_()) + " of " + std::to_string(CoordinatorSharedDataQueue::maxQueueSize) : "unknown"s;
    ELOG_WARNING(logger_, COORDINATOR, "CoordinatorTelemetrySignalsSender: Dropping payload. {} payloads were dropped since the last report (the queue is full or sending failed). Messages in the queue: {}", dropped, queued);
}

} // namespace opentelemetry::php

#pragma once

#include "LoggerInterface.h"
#include <boost/interprocess/ipc/message_queue.hpp>
#include <chrono>
#include <memory>

namespace opentelemetry::php::coordinator {

struct CoordinatorPayload {
    pid_t senderProcessId;
    uint64_t msgId;
    std::size_t payloadTotalSize;
    std::size_t payloadOffset;
    std::array<std::byte, 4064> payload; // it must be last field in the struct. sizeof(CoordinatorPayload) = 4096 bytes with current payload size
};

struct CoordinatorSharedDataQueue {
public:
    constexpr static size_t maxMqPayloadSize = sizeof(CoordinatorPayload);
    constexpr static size_t maxQueueSize = 1000; // about 4 MB of anonymous shared memory, pages are committed when used

    CoordinatorSharedDataQueue(std::shared_ptr<LoggerInterface> logger) : logger_(std::move(logger)) {
    }

    // Waits up to `timeout` for a free slot when the queue is full, a zero timeout does not wait at all.
    // Returns false if the message was not stored.
    bool enqueueMessage(const void *data, size_t size, std::chrono::milliseconds timeout = std::chrono::milliseconds(0)) {
        try {
            // system_clock, same as for timed_receive: Boost.Interprocess timed operations use it
            const bool sent = timeout.count() <= 0 ? queue_->try_send(data, size, 0) : queue_->timed_send(data, size, 0, std::chrono::system_clock::now() + timeout);
            if (!sent) { // the queue is still full, the message is not stored
                if (logger_) {
                    ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorProcess: message_queue is full, message dropped");
                }
                return false;
            }
            return true;
        } catch (boost::interprocess::interprocess_exception &ex) {
            if (logger_) {
                ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorProcess: message_queue send failed: {}", ex.what());
            }
            return false;
        }
    }

    // Number of messages waiting in the queue. It takes the queue lock, so use it rarely (diagnostics only).
    size_t numMessages() {
        try {
            return queue_->get_num_msg();
        } catch (boost::interprocess::interprocess_exception &) {
            return 0;
        }
    }

    bool tryReceiveMessage(char *buffer, size_t bufferSize, size_t &receivedSize) {
        try {
            unsigned int priority = 0;
            return queue_->timed_receive(buffer, bufferSize, receivedSize, priority, std::chrono::system_clock::now() + std::chrono::milliseconds(100));
        } catch (std::exception &ex) {
            if (logger_) {
                ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorProcess: message_queue receive failed: '{}'", ex.what());
            }
            return false;
        }
    }
private:
    std::shared_ptr<boost::interprocess::message_queue> queue_{std::make_shared<boost::interprocess::message_queue>(maxQueueSize, maxMqPayloadSize)};
    std::shared_ptr<LoggerInterface> logger_;
};

} // namespace opentelemetry::php::coordinator
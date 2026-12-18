#pragma once

#include "LoggerInterface.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <stdexcept>
#include <vector>

#include "CoordinatorSharedDataQueue.h"

namespace opentelemetry::php::coordinator {

class ChunkedMessage {
public:
    ChunkedMessage(std::size_t totalSize) : totalSize_(totalSize) {
        data_.reserve(totalSize_);
    }

    // return true if message is complete
    bool addNextChunk(const std::span<const std::byte> chunkData) {
        if (data_.size() + chunkData.size_bytes() > totalSize_) {
            throw std::runtime_error("ChunkedMessage: chunk exceeds total size");
        }

        data_.insert(data_.end(), chunkData.begin(), chunkData.end());
        lastUpdated_ = std::chrono::steady_clock::now();
        return data_.size() == totalSize_;
    }

    const std::vector<std::byte> &getData() const {
        return data_;
    }

    void swapData(std::vector<std::byte> &second) {
        data_.swap(second);
    }

    const std::chrono::steady_clock::time_point &getLastUpdated() const {
        return lastUpdated_;
    }

    size_t getTotalSize() const {
        return totalSize_;
    }

    size_t getCurrentSize() const {
        return data_.size();
    }

private:
    std::size_t totalSize_;
    std::vector<std::byte> data_;
    std::chrono::steady_clock::time_point lastUpdated_;
};

class ChunkedMessageProcessor {
public:
    using sendBuffer_t = std::function<bool(const void *, size_t)>;
    using processMessage_t = std::function<void(const std::span<const std::byte>)>;

    using msgId_t = uint64_t;

    ChunkedMessageProcessor(std::shared_ptr<LoggerInterface> logger, std::shared_ptr<CoordinatorSharedDataQueue> sharedDataQueue, processMessage_t processMessage) : logger_(logger), sharedDataQueue_(std::move(sharedDataQueue)), processMessage_(std::move(processMessage)) {
    }

    bool sendPayload(const std::string &payload);
    // Number of messages waiting in the queue, takes the queue lock: for diagnostics only.
    std::size_t queuedMessages() const {
        return sharedDataQueue_->numMessages();
    }
    void processReceivedChunk(const CoordinatorPayload *chunk, size_t chunkSize);
    void cleanupAbandonedMessages(std::chrono::steady_clock::time_point now, std::chrono::milliseconds maxAge);

    // Receives one chunk and processes it. Called only by the thread of the coordinator process.
    // While TRACE of the COORDINATOR log feature is on, it logs statistics of the receiving side once per second.
    bool tryReceiveMessage(char *buffer, size_t bufferSize);

    // How long a sender waits for a free slot in the queue for every chunk, zero means no waiting. Process wide, updated from the thread configuration.
    // The coordinator discards an incomplete message after 10 seconds, so a wait for one chunk is limited to half of that.
    static constexpr std::chrono::milliseconds maxSendTimeout{5000};
    void setSendTimeout(std::chrono::milliseconds timeout) {
        sendTimeoutMs_.store(std::min(timeout, maxSendTimeout).count(), std::memory_order_relaxed);
    }

private:
    bool sendBuffer(const void *data, size_t size);
    void logConsumerStatsIfDue();

    // Used only by the thread that calls tryReceiveMessage (and, under mutex_, by processReceivedChunk for the message counter).
    // The times are collected only when the TRACE of COORDINATOR was on at the start of the current one second window.
    struct ConsumerStats {
        std::chrono::steady_clock::time_point windowStart{std::chrono::steady_clock::now()};
        std::chrono::nanoseconds inReceive{0};
        std::chrono::nanoseconds inProcessing{0};
        std::size_t chunks = 0;
        std::size_t messages = 0;
        std::size_t bytes = 0;
        std::size_t idleTimeouts = 0;
    };
    ConsumerStats consumerStats_;
    bool collectConsumerStats_ = false;

protected:
    std::mutex mutex_;
    std::shared_ptr<LoggerInterface> logger_;
    std::shared_ptr<CoordinatorSharedDataQueue> sharedDataQueue_;
    processMessage_t processMessage_;
    std::unordered_map<pid_t, std::unordered_map<msgId_t, ChunkedMessage>> recievedMessages_;
    std::atomic<std::chrono::milliseconds::rep> sendTimeoutMs_{0};
    std::atomic<msgId_t> msgId_{0}; // used only for sending; atomic, because in ZTS all threads of a process send through one processor and (sender pid, msgId) must be unique
};

} // namespace opentelemetry::php::coordinator
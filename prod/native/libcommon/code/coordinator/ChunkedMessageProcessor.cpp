#include "ChunkedMessageProcessor.h"
#include "os/OsUtils.h"

namespace opentelemetry::php::coordinator {

bool ChunkedMessageProcessor::sendPayload(const std::string &payload) {
    const msgId_t msgId = ++msgId_;
    std::size_t dataPayloadSize = sizeof(CoordinatorPayload::payload);

    const std::chrono::milliseconds chunkSendTimeout{sendTimeoutMs_.load(std::memory_order_relaxed)};

    CoordinatorPayload chunk;
    chunk.senderProcessId = opentelemetry::osutils::getCurrentProcessId();
    chunk.msgId = msgId;
    chunk.payloadTotalSize = payload.size();
    chunk.payloadOffset = 0;

    while (chunk.payloadOffset < payload.size()) {
        size_t chunkSize = std::min(dataPayloadSize, payload.size() - chunk.payloadOffset);

        ELOG_TRACE(logger_, COORDINATOR, "ChunkedMessageProcessor: sending chunked message. msgId: {}, offset: {}, size: {}, totalSize: {}, data size in chunk: {}", msgId, chunk.payloadOffset, chunkSize, payload.size(), chunkSize + offsetof(CoordinatorPayload, payload));

        std::memcpy(chunk.payload.data(), payload.data() + chunk.payloadOffset, chunkSize);

        if (!sharedDataQueue_->enqueueMessage(&chunk, chunkSize + offsetof(CoordinatorPayload, payload), chunkSendTimeout)) {
            // the caller reports the dropped payload (rate limited); this is the detail for diagnostics: which chunk of the message did not fit
            ELOG_TRACE(logger_, COORDINATOR, "ChunkedMessageProcessor: failed to send chunked message. msgId: {}, offset: {}, totalSize: {}", msgId, chunk.payloadOffset, payload.size());
            return false;
        }

        chunk.payloadOffset += chunkSize;
    }
    return true;
}

void ChunkedMessageProcessor::processReceivedChunk(const CoordinatorPayload *chunk, size_t chunkSize) {
    ELOG_TRACE(logger_, COORDINATOR, "ChunkedMessageProcessor: received chunked message. pid: {}, msgId: {}, offset: {}, chunkSize: {}, totalSize: {}", chunk->senderProcessId, chunk->msgId, chunk->payloadOffset, chunkSize, chunk->payloadTotalSize);
    std::unique_lock<std::mutex> lock(mutex_);

    auto &messagesForSender = recievedMessages_[chunk->senderProcessId];
    auto it = messagesForSender.find(chunk->msgId);
    if (it == messagesForSender.end()) {
        it = messagesForSender.emplace(chunk->msgId, ChunkedMessage(chunk->payloadTotalSize)).first;
    }

    ChunkedMessage &message = it->second;

    std::size_t payloadSize = chunkSize - offsetof(CoordinatorPayload, payload); // actual payload size in this chunk
    std::span<const std::byte> chunkData(chunk->payload.data(), payloadSize);

    // Validate offset
    if (message.getCurrentSize() != chunk->payloadOffset) {
        throw std::runtime_error(std::format("ChunkedMessageProcessor: received chunk with unexpected offset: {}, expected: {}. pid: {}, msgId: {}", chunk->payloadOffset, message.getCurrentSize(), chunk->senderProcessId, chunk->msgId));
    }

    // Validate offset + size does not exceed total size
    if (chunk->payloadOffset + payloadSize > chunk->payloadTotalSize) {
        throw std::runtime_error(std::format("ChunkedMessageProcessor: received chunk exceeds total payload size. Size: {}, offset: {},  expected: {}", payloadSize, chunk->payloadOffset, chunk->payloadTotalSize));
    }

    if (message.addNextChunk(chunkData)) {
        ELOG_TRACE(logger_, COORDINATOR, "ChunkedMessageProcessor: received chunked message. pid: {}, msgId: {}, offset: {}, receivedSize: {}, totalSize: {}. Message complete, processing.", chunk->senderProcessId, chunk->msgId, chunk->payloadOffset, message.getData().size(), chunk->payloadTotalSize);

        std::vector<std::byte> data;
        message.swapData(data);

        ++consumerStats_.messages;
        messagesForSender.erase(it);
        if (messagesForSender.empty()) {
            recievedMessages_.erase(chunk->senderProcessId);
        }

        lock.unlock();
        processMessage_(data);

    } else {
        ELOG_TRACE(logger_, COORDINATOR, "ChunkedMessageProcessor: received chunked message. msgId: {}, offset: {}, receivedSize: {}, totalSize: {}", chunk->msgId, chunk->payloadOffset, message.getData().size(), chunk->payloadTotalSize);
    }
}

void ChunkedMessageProcessor::cleanupAbandonedMessages(std::chrono::steady_clock::time_point now, std::chrono::milliseconds maxAge) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto senderIt = recievedMessages_.begin(); senderIt != recievedMessages_.end();) {
        auto &messagesForSender = senderIt->second;
        for (auto msgIt = messagesForSender.begin(); msgIt != messagesForSender.end();) {
            if (now - msgIt->second.getLastUpdated() > maxAge) {
                ELOG_DEBUG(logger_, COORDINATOR, "ChunkedMessageProcessor: cleaning up old message from sender pid {} msgId {}", senderIt->first, msgIt->first);
                msgIt = messagesForSender.erase(msgIt);
            } else {
                ++msgIt;
            }
        }

        if (messagesForSender.empty()) {
            senderIt = recievedMessages_.erase(senderIt);
        } else {
            ++senderIt;
        }
    }
}

bool ChunkedMessageProcessor::tryReceiveMessage(char *buffer, size_t bufferSize) {
    using clock = std::chrono::steady_clock;
    const bool collect = collectConsumerStats_;
    size_t receivedSize = 0;

    const auto beforeReceive = collect ? clock::now() : clock::time_point{};
    const bool received = sharedDataQueue_->tryReceiveMessage(buffer, bufferSize, receivedSize);
    const auto afterReceive = collect ? clock::now() : clock::time_point{};
    if (received) {
        processReceivedChunk(reinterpret_cast<const CoordinatorPayload *>(buffer), receivedSize);
    }

    if (collect) {
        consumerStats_.inReceive += afterReceive - beforeReceive;
        if (received) {
            consumerStats_.inProcessing += clock::now() - afterReceive;
            ++consumerStats_.chunks;
            consumerStats_.bytes += receivedSize;
        } else {
            ++consumerStats_.idleTimeouts;
        }
    }

    logConsumerStatsIfDue();
    return received;
}

void ChunkedMessageProcessor::logConsumerStatsIfDue() {
    using namespace std::chrono;
    const auto now = steady_clock::now();
    const auto window = now - consumerStats_.windowStart;
    if (window < seconds(1)) {
        return;
    }

    if (collectConsumerStats_ && consumerStats_.chunks > 0) {
        ELOG_TRACE(logger_, COORDINATOR,
                   "ChunkedMessageProcessor: consumer, last {} ms: chunks {}, messages {}, bytes {}, in receive call {} ms (waiting for data or for the queue lock), in processing {} ms, idle receive timeouts {}, queue depth now {}",
                   duration_cast<milliseconds>(window).count(), consumerStats_.chunks, consumerStats_.messages, consumerStats_.bytes,
                   duration_cast<milliseconds>(consumerStats_.inReceive).count(), duration_cast<milliseconds>(consumerStats_.inProcessing).count(),
                   consumerStats_.idleTimeouts, sharedDataQueue_->numMessages());
    }

    // The log level can change at runtime, so it is checked once per window, not per chunk
    consumerStats_ = ConsumerStats{};
    consumerStats_.windowStart = now;
    collectConsumerStats_ = logger_ && logger_->doesFeatureMeetsLevelCondition(LogLevel::logLevel_trace, LogFeature::COORDINATOR);
}

} // namespace opentelemetry::php::coordinator

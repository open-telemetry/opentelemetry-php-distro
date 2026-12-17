#include "coordinator/ChunkedMessageProcessor.h"
#include "Logger.h"
#include "coordinator/CoordinatorSharedDataQueue.h"
#include "gmock/gmock.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <gmock/gmock.h>

namespace opentelemetry::php::coordinator {

class ChunkedMessageProcessorActionsMock {
public:
    MOCK_METHOD(void, processReceivedMessage, (const std::span<const std::byte> data));
};

class TestableChunkedMessageProcessor : public opentelemetry::php::coordinator::ChunkedMessageProcessor {
public:
    template <typename... Args>
        TestableChunkedMessageProcessor(Args&&... args)
            : ChunkedMessageProcessor(std::forward<Args>(args)...) {}

    FRIEND_TEST(ChunkedMessageProcessorTest, ShortPayloadIsImmediatelyProcessedUponReception);
    FRIEND_TEST(ChunkedMessageProcessorTest, LongerPayloadIsStoredUntilCompleteUponReception);
    FRIEND_TEST(ChunkedMessageProcessorTest, cleanupAbandonedMessagesRemovesPartialMessage);
};

class ChunkedMessageProcessorTest : public ::testing::Test {
public:
    ChunkedMessageProcessorTest() {

        if (std::getenv("OTEL_PHP_DEBUG_LOG_TESTS")) {
            auto serr = std::make_shared<opentelemetry::php::LoggerSinkStdErr>();
            serr->setLevel(logLevel_trace);
            reinterpret_cast<opentelemetry::php::Logger *>(log_.get())->attachSink(serr);
        }
    }

protected:
    ::testing::StrictMock<ChunkedMessageProcessorActionsMock> mock_;
    std::shared_ptr<LoggerInterface> log_ = std::make_shared<opentelemetry::php::Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>());
    std::shared_ptr<CoordinatorSharedDataQueue> sharedDataQueue_ = std::make_shared<CoordinatorSharedDataQueue>(log_);
    std::shared_ptr<TestableChunkedMessageProcessor> processor_{std::make_shared<TestableChunkedMessageProcessor>(log_, sharedDataQueue_, [&](const std::span<const std::byte> data) { mock_.processReceivedMessage(data); })};
};

TEST_F(ChunkedMessageProcessorTest, sendPayload) {
    std::string testPayload(17000, 'A');

    ASSERT_GT(testPayload.size(), CoordinatorSharedDataQueue::maxMqPayloadSize);
    EXPECT_TRUE(processor_->sendPayload(testPayload));

    EXPECT_CALL(mock_, processReceivedMessage(::testing::_)).Times(1).WillOnce(::testing::WithArgs<0>(::testing::Invoke([&](std::span<const std::byte> data) {
        EXPECT_EQ(data.size(), testPayload.size());
        ASSERT_TRUE(std::ranges::equal(data, std::as_bytes(std::span<const char>(testPayload.data(), testPayload.size()))));
    })));

    char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];
    while (processor_->tryReceiveMessage(buffer, CoordinatorSharedDataQueue::maxMqPayloadSize))
        ;
}

TEST_F(ChunkedMessageProcessorTest, sendPayload_maxPayloadDataSize) {
    std::string testPayload(sizeof(CoordinatorPayload::payload), 'A');

    ASSERT_EQ(testPayload.size(), sizeof(CoordinatorPayload::payload));
    EXPECT_TRUE(processor_->sendPayload(testPayload));

    EXPECT_CALL(mock_, processReceivedMessage(::testing::_)).Times(1).WillOnce(::testing::WithArgs<0>(::testing::Invoke([&](std::span<const std::byte> data) {
        EXPECT_EQ(data.size(), testPayload.size());
        ASSERT_TRUE(std::ranges::equal(data, std::as_bytes(std::span<const char>(testPayload.data(), testPayload.size()))));
    })));

    char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];
    while (processor_->tryReceiveMessage(buffer, CoordinatorSharedDataQueue::maxMqPayloadSize))
        ;
}

TEST_F(ChunkedMessageProcessorTest, sendPayload_maxPayloadDataSizePlusOne) {
    std::string testPayload(sizeof(CoordinatorPayload::payload) + 1, 'A');

    ASSERT_EQ(testPayload.size(), sizeof(CoordinatorPayload::payload) + 1);
    EXPECT_TRUE(processor_->sendPayload(testPayload));

    EXPECT_CALL(mock_, processReceivedMessage(::testing::_)).Times(1).WillOnce(::testing::WithArgs<0>(::testing::Invoke([&](std::span<const std::byte> data) {
        EXPECT_EQ(data.size(), testPayload.size());
        ASSERT_TRUE(std::ranges::equal(data, std::as_bytes(std::span<const char>(testPayload.data(), testPayload.size()))));
    })));

    char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];
    while (processor_->tryReceiveMessage(buffer, CoordinatorSharedDataQueue::maxMqPayloadSize))
        ;
}

TEST_F(ChunkedMessageProcessorTest, sendPayload_smallSingleChunk) {
    std::string testPayload = "ABCDEF";

    EXPECT_TRUE(processor_->sendPayload(testPayload));

    EXPECT_CALL(mock_, processReceivedMessage(::testing::_)).Times(1).WillOnce(::testing::WithArgs<0>(::testing::Invoke([&](std::span<const std::byte> data) {
        EXPECT_EQ(data.size(), testPayload.size());
        ASSERT_TRUE(std::ranges::equal(data, std::as_bytes(std::span<const char>(testPayload.data(), testPayload.size()))));
    })));

    char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];
    while (processor_->tryReceiveMessage(buffer, CoordinatorSharedDataQueue::maxMqPayloadSize))
        ;
}

TEST_F(ChunkedMessageProcessorTest, sendPayload_emptyPayload) {
    std::string testPayload = "";

    EXPECT_TRUE(processor_->sendPayload(testPayload));

    EXPECT_CALL(mock_, processReceivedMessage(::testing::_)).Times(0);

    char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];
    while (processor_->tryReceiveMessage(buffer, CoordinatorSharedDataQueue::maxMqPayloadSize))
        ;
}

TEST_F(ChunkedMessageProcessorTest, cleanupAbandonedMessagesRemovesPartialMessage) {
    constexpr size_t capacity = sizeof(CoordinatorPayload::payload);
    size_t totalSize = capacity * 2 + 10; // message needing 3 chunks
    // std::vector<std::byte> data(totalSize, std::byte{1});

    CoordinatorPayload chunk;
    chunk.senderProcessId = 1;
    chunk.msgId = 777;
    chunk.payloadTotalSize = totalSize;
    chunk.payloadOffset = 0;
    chunk.payload.fill(std::byte{1});

    ASSERT_TRUE(processor_->recievedMessages_.empty());

    EXPECT_NO_THROW(processor_->processReceivedChunk(&chunk, sizeof(CoordinatorPayload)));

    ASSERT_EQ(processor_->recievedMessages_.size(), 1u);

    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    chunk.senderProcessId = 2;
    EXPECT_NO_THROW(processor_->processReceivedChunk(&chunk, sizeof(CoordinatorPayload)));

    auto now = std::chrono::steady_clock::now();
    processor_->cleanupAbandonedMessages(now, std::chrono::milliseconds(9)); // should cleanup only first message at first attempt
    ASSERT_EQ(processor_->recievedMessages_.size(), 1u);

    // Cleanup after large time advance
    processor_->cleanupAbandonedMessages(now + std::chrono::hours(1), std::chrono::seconds(1));

    ASSERT_TRUE(processor_->recievedMessages_.empty());
}

TEST_F(ChunkedMessageProcessorTest, processReceivedChunkWithInvalidSize) {
    CoordinatorPayload chunk;
    chunk.senderProcessId = getpid();
    chunk.msgId = 1;
    chunk.payloadTotalSize = 100;
    chunk.payloadOffset = 0;

    // Size smaller than header
    EXPECT_THROW(processor_->processReceivedChunk(&chunk, offsetof(CoordinatorPayload, payload) - 1), std::runtime_error);
}

TEST_F(ChunkedMessageProcessorTest, processReceivedChunkWithMismatchedOffset) {
    CoordinatorPayload chunk;
    chunk.senderProcessId = getpid();
    chunk.msgId = 1;
    chunk.payloadTotalSize = 10000;
    chunk.payloadOffset = 0;

    processor_->processReceivedChunk(&chunk, sizeof(CoordinatorPayload));

    // Send chunk with wrong offset (not sequential)
    chunk.payloadOffset = 8000; // skipping chunks
    EXPECT_THROW(processor_->processReceivedChunk(&chunk, sizeof(CoordinatorPayload)), std::runtime_error);
}

// All threads of a ZTS process send through one processor to one queue; a message that was reported as sent must arrive complete, also when the queue gets full.
TEST(ChunkedMessageProcessorThreadsTest, MultiChunkMessagesFromManyThreadsArriveComplete) {
    auto log = std::make_shared<opentelemetry::php::Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>());
    auto queue = std::make_shared<CoordinatorSharedDataQueue>(log);
    std::atomic<size_t> received{0};
    std::atomic<size_t> badPayload{0};
    ChunkedMessageProcessor processor(log, queue, [&](const std::span<const std::byte> data) {
        ++received;
        if (data.size() != 4100) {
            ++badPayload;
        }
    });
    // waiting for free slots keeps the senders from dropping the chunks while the receiver is busy
    processor.setSendTimeout(std::chrono::seconds(5));

    constexpr size_t threads = 8;
    constexpr size_t perThread = 3000;
    std::atomic<size_t> sendFailed{0};
    std::atomic<size_t> sentOk{0};
    std::atomic<bool> sendersDone{false};
    std::atomic<size_t> exceptions{0};

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    std::thread receiver([&] {
        char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];
        for (;;) {
            try {
                processor.tryReceiveMessage(buffer, sizeof(buffer));
            } catch (std::exception const &) {
                ++exceptions;
            }
            // a message whose chunk was dropped by a full queue never completes, so do not wait for it forever
            if (sendersDone.load() && (received.load() + exceptions.load() >= sentOk.load() || std::chrono::steady_clock::now() > deadline)) {
                break;
            }
        }
    });

    std::vector<std::thread> senders;
    for (size_t t = 0; t < threads; ++t) {
        senders.emplace_back([&] {
            std::string payload(4100, 'x');
            for (size_t i = 0; i < perThread; ++i) {
                if (processor.sendPayload(payload)) {
                    ++sentOk;
                } else {
                    ++sendFailed;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
        });
    }
    for (auto &s : senders) {
        s.join();
    }
    sendersDone = true;
    receiver.join();

    EXPECT_GT(sentOk.load(), 0u) << "no payload was sent successfully";
    EXPECT_EQ(exceptions.load(), 0u) << "sendFailed: " << sendFailed.load();
    EXPECT_EQ(badPayload.load(), 0u);
    EXPECT_EQ(received.load(), sentOk.load()) << "sendFailed: " << sendFailed.load();
}

TEST(ChunkedMessageProcessorThreadsTest, EnqueueReportsFullQueue) {
    auto log = std::make_shared<opentelemetry::php::Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>());
    CoordinatorSharedDataQueue queue(log);
    char msg[CoordinatorSharedDataQueue::maxMqPayloadSize] = {};
    for (size_t i = 0; i < CoordinatorSharedDataQueue::maxQueueSize; ++i) {
        ASSERT_TRUE(queue.enqueueMessage(msg, sizeof(msg)));
    }
    EXPECT_FALSE(queue.enqueueMessage(msg, sizeof(msg)));

    size_t n = 0;
    ASSERT_TRUE(queue.tryReceiveMessage(msg, sizeof(msg), n));
    EXPECT_TRUE(queue.enqueueMessage(msg, sizeof(msg)));
}

namespace {

class CapturingLogger : public opentelemetry::php::LoggerInterface {
public:
    explicit CapturingLogger(bool traceEnabled) : traceEnabled_(traceEnabled) {
    }

    void log(LogLevel, const std::string &message) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        messages_.push_back(message);
    }
    void printf(LogLevel, const char *, ...) const override {
    }
    bool doesMeetsLevelCondition(LogLevel) const override {
        return traceEnabled_;
    }
    bool doesFeatureMeetsLevelCondition(LogLevel, opentelemetry::php::LogFeature) const override {
        return traceEnabled_;
    }
    LogLevel getMaxLogLevel() const override {
        return traceEnabled_ ? LogLevel::logLevel_trace : LogLevel::logLevel_off;
    }
    void setLogFeatures(std::unordered_map<opentelemetry::php::LogFeature, LogLevel>) override {
    }

    size_t countContaining(const std::string &text) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<size_t>(std::count_if(messages_.begin(), messages_.end(), [&](auto const &m) { return m.find(text) != std::string::npos; }));
    }

private:
    bool traceEnabled_;
    mutable std::mutex mutex_;
    mutable std::vector<std::string> messages_;
};

// Sends and receives messages for a bit more than two seconds, the statistics are logged once per second and collected from the second window on
size_t runConsumerAndCountStatsLogs(bool traceEnabled) {
    auto log = std::make_shared<CapturingLogger>(traceEnabled);
    auto queue = std::make_shared<CoordinatorSharedDataQueue>(log);
    ChunkedMessageProcessor processor(log, queue, [](const std::span<const std::byte>) {});
    char buffer[CoordinatorSharedDataQueue::maxMqPayloadSize];

    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(2300);
    while (std::chrono::steady_clock::now() < end) {
        processor.sendPayload(std::string(100, 'x'));
        while (processor.tryReceiveMessage(buffer, sizeof(buffer))) {
        }
    }
    return log->countContaining("consumer, last");
}

} // namespace

TEST(ChunkedMessageProcessorThreadsTest, ConsumerStatisticsAreLoggedOnlyWhenTraceIsOn) {
    EXPECT_GE(runConsumerAndCountStatsLogs(true), 1u);
    EXPECT_EQ(runConsumerAndCountStatsLogs(false), 0u);
}

TEST(ChunkedMessageProcessorThreadsTest, EnqueueWaitsForRoomOnlyWhenTimeoutIsSet) {
    using namespace std::chrono;
    auto log = std::make_shared<opentelemetry::php::Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>());
    CoordinatorSharedDataQueue queue(log);
    char msg[CoordinatorSharedDataQueue::maxMqPayloadSize] = {};
    for (size_t i = 0; i < CoordinatorSharedDataQueue::maxQueueSize; ++i) {
        ASSERT_TRUE(queue.enqueueMessage(msg, sizeof(msg)));
    }

    auto start = steady_clock::now();
    EXPECT_FALSE(queue.enqueueMessage(msg, sizeof(msg), milliseconds(0)));
    EXPECT_LT(steady_clock::now() - start, milliseconds(20)) << "a zero timeout must not wait";

    start = steady_clock::now();
    EXPECT_FALSE(queue.enqueueMessage(msg, sizeof(msg), milliseconds(50)));
    EXPECT_GE(steady_clock::now() - start, milliseconds(40)) << "a positive timeout waits for room";
}

TEST(ChunkedMessageProcessorThreadsTest, SendPayloadDoesNotWaitByDefault) {
    using namespace std::chrono;
    auto log = std::make_shared<opentelemetry::php::Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>());
    auto queue = std::make_shared<CoordinatorSharedDataQueue>(log);
    ChunkedMessageProcessor processor(log, queue, [](const std::span<const std::byte>) {});
    char msg[CoordinatorSharedDataQueue::maxMqPayloadSize] = {};
    for (size_t i = 0; i < CoordinatorSharedDataQueue::maxQueueSize; ++i) {
        ASSERT_TRUE(queue->enqueueMessage(msg, sizeof(msg)));
    }

    const auto start = steady_clock::now();
    EXPECT_FALSE(processor.sendPayload(std::string(100, 'x')));
    EXPECT_LT(steady_clock::now() - start, milliseconds(20));

    processor.setSendTimeout(milliseconds(50));
    const auto start2 = steady_clock::now();
    EXPECT_FALSE(processor.sendPayload(std::string(100, 'x')));
    EXPECT_GE(steady_clock::now() - start2, milliseconds(40));
}
}

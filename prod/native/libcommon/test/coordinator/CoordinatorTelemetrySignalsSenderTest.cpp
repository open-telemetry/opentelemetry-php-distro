#include "coordinator/CoordinatorTelemetrySignalsSender.h"
#include "Logger.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <gtest/gtest.h>
#include <gmock/gmock.h>

using namespace std::literals;

namespace opentelemetry::php::coordinator {

namespace {

class CountingSink : public LoggerSinkInterface {
public:
    LogLevel getLevel() const override {
        return LogLevel::logLevel_warning;
    }
    void setLevel(LogLevel) override {
    }
    void writeLog(std::string const &, std::string_view message, std::string_view, std::string_view, std::string_view) const override {
        ++lines;
        lastMessage = std::string(message);
    }
    mutable std::atomic<int> lines{0};
    mutable std::string lastMessage;
};

} // namespace

TEST(CoordinatorTelemetrySignalsSenderTest, DroppedPayloadsAreReportedOncePerSecond) {
    auto sink = std::make_shared<CountingSink>();
    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{sink});
    CoordinatorTelemetrySignalsSender sender(logger, [](std::string const &) { return false; }, []() -> std::size_t { return 1000; });

    std::vector<std::byte> data(10);
    for (int i = 0; i < 1000; ++i) {
        sender.enqueue(1, std::span<std::byte>(data));
    }
    EXPECT_EQ(sink->lines.load(), 1);
    EXPECT_NE(sink->lastMessage.find("Dropping payload"), std::string::npos);

    std::this_thread::sleep_for(1100ms);
    sender.enqueue(1, std::span<std::byte>(data));
    EXPECT_EQ(sink->lines.load(), 2);
    EXPECT_NE(sink->lastMessage.find("1000 payloads were dropped"), std::string::npos);
    EXPECT_NE(sink->lastMessage.find("Messages in the queue: 1000 of "), std::string::npos);
}

TEST(CoordinatorTelemetrySignalsSenderTest, DropsAtTheEndOfABurstAreReportedByTheNextPayloadThatGoesThrough) {
    auto sink = std::make_shared<CountingSink>();
    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{sink});
    std::atomic<bool> succeed = false;
    CoordinatorTelemetrySignalsSender sender(logger, [&](std::string const &) { return succeed.load(); });

    std::vector<std::byte> data(10);
    for (int i = 0; i < 50; ++i) {
        sender.enqueue(1, std::span<std::byte>(data));
    }
    EXPECT_EQ(sink->lines.load(), 1);

    succeed = true;
    sender.enqueue(1, std::span<std::byte>(data));
    EXPECT_EQ(sink->lines.load(), 1); // less than a second since the last report

    std::this_thread::sleep_for(1100ms);
    sender.enqueue(1, std::span<std::byte>(data));
    EXPECT_EQ(sink->lines.load(), 2);
    EXPECT_NE(sink->lastMessage.find("49 payloads were dropped"), std::string::npos);

    sender.enqueue(1, std::span<std::byte>(data));
    EXPECT_EQ(sink->lines.load(), 2); // nothing more to report
}

TEST(CoordinatorTelemetrySignalsSenderTest, DropsNotReportedYetAreReportedWhenTheSenderIsDestroyed) {
    auto sink = std::make_shared<CountingSink>();
    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{sink});
    {
        CoordinatorTelemetrySignalsSender sender(logger, [](std::string const &) { return false; });
        std::vector<std::byte> data(10);
        for (int i = 0; i < 20; ++i) {
            sender.enqueue(1, std::span<std::byte>(data));
        }
        EXPECT_EQ(sink->lines.load(), 1);
    }
    EXPECT_EQ(sink->lines.load(), 2);
    EXPECT_NE(sink->lastMessage.find("19 payloads were dropped"), std::string::npos);
}

TEST(CoordinatorTelemetrySignalsSenderTest, FailedConnectionCommandsAreReportedOncePerSecond) {
    auto sink = std::make_shared<CountingSink>();
    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{sink});
    CoordinatorTelemetrySignalsSender sender(logger, [](std::string const &) { return false; });

    for (int i = 0; i < 100; ++i) {
        sender.initializeConnection("http://localhost:4318/v1/traces", 1, "application/x-protobuf", {}, 10s, 3, 100ms, {});
    }
    EXPECT_EQ(sink->lines.load(), 1);
    EXPECT_NE(sink->lastMessage.find("Dropping payload"), std::string::npos);
}

TEST(CoordinatorTelemetrySignalsSenderTest, ForkedProcessDoesNotReportTheDropsOfItsParent) {
    auto sink = std::make_shared<CountingSink>();
    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{sink});
    std::atomic<bool> succeed = false;
    CoordinatorTelemetrySignalsSender sender(logger, [&](std::string const &) { return succeed.load(); });

    std::vector<std::byte> data(10);
    for (int i = 0; i < 20; ++i) {
        sender.enqueue(1, std::span<std::byte>(data));
    }
    ASSERT_EQ(sink->lines.load(), 1); // the other 19 drops are not reported yet

    pid_t pid = fork();
    ASSERT_GE(pid, 0);
    if (pid == 0) {
        succeed = true;
        std::this_thread::sleep_for(1100ms);
        sender.enqueue(1, std::span<std::byte>(data)); // would report the 19 drops of the parent
        _exit(sink->lines.load() == 1 ? 0 : 1);
    }
    int status = 0;
    ASSERT_EQ(waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
}

TEST(CoordinatorTelemetrySignalsSenderTest, NothingIsLoggedWhenPayloadsAreSent) {
    auto sink = std::make_shared<CountingSink>();
    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{sink});
    CoordinatorTelemetrySignalsSender sender(logger, [](std::string const &) { return true; });

    std::vector<std::byte> data(10);
    for (int i = 0; i < 100; ++i) {
        sender.enqueue(1, std::span<std::byte>(data));
    }
    EXPECT_EQ(sink->lines.load(), 0);
}

} // namespace opentelemetry::php::coordinator

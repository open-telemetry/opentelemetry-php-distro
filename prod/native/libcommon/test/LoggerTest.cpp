
#include "Logger.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <vector>
#include <string_view>
#include <thread>
#include <gtest/gtest.h>
#include <gmock/gmock.h>

using namespace std::literals;

namespace opentelemetry::php {

class LoggerSinkMock : public LoggerSinkInterface {
public:
    MOCK_METHOD(LogLevel, getLevel, (), (const, override));
    MOCK_METHOD(void, setLevel, (LogLevel), (override));
    MOCK_METHOD(void, writeLog, (std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process), (const, override));
    MOCK_METHOD(void, lockForFork, (), (override));
    MOCK_METHOD(void, unlockAfterFork, (), (override));
};


class LoggerTest : public ::testing::Test {
public:

protected:
    std::shared_ptr<LoggerSinkMock> sink_ = std::make_shared<::testing::StrictMock<LoggerSinkMock>>();
    Logger log_{{sink_}};
};

TEST_F(LoggerTest, test) {
    EXPECT_CALL(*sink_, getLevel).WillOnce(::testing::Return(LogLevel::logLevel_info));
    EXPECT_CALL(*sink_, writeLog(::testing::_, ::testing::_, ::testing::_, "[INFO    ]"s, ::testing::_)).Times(1);

    log_.printf(LogLevel::logLevel_info, "very basic log %d", 1234);
}

TEST(LoggerForkTest, LogWaitsBetweenPreforkAndPostfork) {
    auto fileSink = std::make_shared<LoggerSinkFile>();
    fileSink->setLevel(LogLevel::logLevel_info);
    char path[] = "/tmp/otel_logger_test_XXXXXX";
    int fd = mkstemp(path);
    ASSERT_GE(fd, 0);
    close(fd);
    ASSERT_TRUE(fileSink->reopen(path));
    Logger log{{fileSink}};

    std::atomic<bool> logged = false;
    log.prefork();
    std::thread other([&] {
        log.printf(LogLevel::logLevel_info, "from another thread");
        logged = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(logged);

    log.postfork(false);
    other.join();
    EXPECT_TRUE(logged);
    std::remove(path);
}

TEST(LoggerForkTest, FileSinkLockForForkBlocksReopenAndWrite) {
    auto fileSink = std::make_shared<LoggerSinkFile>();
    fileSink->setLevel(LogLevel::logLevel_info);
    char path[] = "/tmp/otel_logger_test_XXXXXX";
    int fd = mkstemp(path);
    ASSERT_GE(fd, 0);
    close(fd);
    ASSERT_TRUE(fileSink->reopen(path));

    std::atomic<bool> reopened = false;
    std::atomic<bool> written = false;
    fileSink->lockForFork();
    std::thread reopenThread([&] {
        fileSink->reopen(path);
        reopened = true;
    });
    std::thread writeThread([&] {
        fileSink->writeLog("line\n", "line"sv, ""sv, ""sv, ""sv);
        written = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(reopened);
    EXPECT_FALSE(written);

    fileSink->unlockAfterFork();
    reopenThread.join();
    writeThread.join();
    EXPECT_TRUE(reopened);
    EXPECT_TRUE(written);
    std::remove(path);
}

namespace {
class BlockingSink : public LoggerSinkInterface {
public:
    LogLevel getLevel() const override {
        return LogLevel::logLevel_info;
    }
    void setLevel(LogLevel) override {
    }
    void writeLog(std::string const &, std::string_view, std::string_view, std::string_view, std::string_view) const override {
        entered = true;
        while (!release) {
            std::this_thread::yield();
        }
    }
    mutable std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
};
} // namespace

TEST(LoggerForkTest, PreforkWaitsForWritesInProgress) {
    auto sink = std::make_shared<BlockingSink>();
    Logger log{{sink}};
    std::thread writer([&] { log.printf(LogLevel::logLevel_info, "a write in progress"); });
    while (!sink->entered) {
        std::this_thread::yield();
    }

    std::atomic<bool> preforked = false;
    std::thread forker([&] {
        log.prefork();
        preforked = true;
        log.postfork(false);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(preforked);

    sink->release = true;
    writer.join();
    forker.join();
    EXPECT_TRUE(preforked);
}

TEST(LoggerForkTest, PreforkAndPostforkCallSinks) {
    auto sink = std::make_shared<::testing::StrictMock<LoggerSinkMock>>();
    EXPECT_CALL(*sink, lockForFork).Times(1);
    EXPECT_CALL(*sink, unlockAfterFork).Times(1);
    Logger log{{sink}};
    log.prefork();
    log.postfork(false);
}

TEST(LoggerConcurrencyTest, SettingTheFeaturesRepeatedlyKeepsTheLastOnes) {
    auto sink = std::make_shared<::testing::NiceMock<LoggerSinkMock>>();
    ON_CALL(*sink, getLevel).WillByDefault(::testing::Return(LogLevel::logLevel_error));
    Logger log{{sink}};

    for (int i = 0; i < 1000; ++i) {
        log.setLogFeatures({{LogFeature::MODULE, LogLevel::logLevel_debug}});
        EXPECT_TRUE(log.doesFeatureMeetsLevelCondition(LogLevel::logLevel_debug, LogFeature::MODULE));
        log.setLogFeatures({{LogFeature::MODULE, LogLevel::logLevel_error}});
        EXPECT_FALSE(log.doesFeatureMeetsLevelCondition(LogLevel::logLevel_debug, LogFeature::MODULE));
    }
}

TEST(LoggerConcurrencyTest, AttachSinkWhileOtherThreadsLog) {
    auto first = std::make_shared<::testing::NiceMock<LoggerSinkMock>>();
    ON_CALL(*first, getLevel).WillByDefault(::testing::Return(LogLevel::logLevel_info));
    Logger log{{first}};

    std::atomic<bool> stop = false;
    std::vector<std::thread> loggers;
    for (int i = 0; i < 4; ++i) {
        loggers.emplace_back([&] {
            while (!stop) {
                log.printf(LogLevel::logLevel_info, "message");
                (void)log.doesMeetsLevelCondition(LogLevel::logLevel_debug);
            }
        });
    }
    for (int i = 0; i < 50; ++i) {
        auto sink = std::make_shared<::testing::NiceMock<LoggerSinkMock>>();
        ON_CALL(*sink, getLevel).WillByDefault(::testing::Return(LogLevel::logLevel_off));
        log.attachSink(sink);
    }
    stop = true;
    for (auto &t : loggers) {
        t.join();
    }
}

TEST_F(LoggerTest, LoggerIsTheOutermostForkable) {
    EXPECT_EQ(log_.forkOrder(), ForkOrder::Outermost);
}

TEST_F(LoggerTest, LogLevelConditionNotMeet) {
    EXPECT_CALL(*sink_, getLevel).WillOnce(::testing::Return(LogLevel::logLevel_info));
    EXPECT_CALL(*sink_, writeLog(::testing::_, ::testing::_, ::testing::_, ::testing::_, ::testing::_)).Times(0);

    log_.printf(LogLevel::logLevel_debug, "very basic log %d", 1234);
}

TEST_F(LoggerTest, LogLevelConditionAbove) {
    EXPECT_CALL(*sink_, getLevel).WillOnce(::testing::Return(LogLevel::logLevel_debug));
    EXPECT_CALL(*sink_, writeLog(::testing::_, ::testing::_, ::testing::_, ::testing::_, ::testing::_)).Times(1);

    log_.printf(LogLevel::logLevel_info, "very basic log %d", 1234);
}

TEST_F(LoggerTest, LogLevelConditionSame) {
    EXPECT_CALL(*sink_, getLevel).WillOnce(::testing::Return(LogLevel::logLevel_info));
    EXPECT_CALL(*sink_, writeLog(::testing::_, ::testing::_, ::testing::_, ::testing::_, ::testing::_)).Times(1);

    log_.printf(LogLevel::logLevel_info, "very basic log %d", 1234);
}

TEST_F(LoggerTest, Formatting) {
    EXPECT_CALL(*sink_, getLevel).WillOnce(::testing::Return(LogLevel::logLevel_info));

    auto testFormattedString = [](std::string const &str) {
        ASSERT_TRUE(str.ends_with("[INFO    ] very basic log 1234\n"s));
        ASSERT_NE(str.find("["s + std::to_string(getpid()) + "/"s), std::string::npos);
    };
    auto testFormattedPid = [](std::string_view str) {
        ASSERT_NE(str.find("["s + std::to_string(getpid()) + "/"s), std::string::npos);
    };
    auto testFormattedTime = [](std::string_view str) {
        ASSERT_EQ(str.length(), 39u);
        ASSERT_TRUE(str.ends_with(" UTC]"sv));
    };

    EXPECT_CALL(*sink_, writeLog(::testing::_, "very basic log 1234", ::testing::_, "[INFO    ]"s, ::testing::_))
        .WillOnce(
            ::testing::DoAll(
                ::testing::WithArg<0>(::testing::Invoke(testFormattedString)),
                ::testing::WithArg<2>(::testing::Invoke(testFormattedTime)),
                ::testing::WithArg<4>(::testing::Invoke(testFormattedPid))
                ));

    log_.printf(LogLevel::logLevel_info, "very basic log %d", 1234);
}

} // namespace opentelemetry::php

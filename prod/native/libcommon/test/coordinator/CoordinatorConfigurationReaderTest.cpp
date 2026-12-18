#include "coordinator/CoordinatorConfigurationProvider.h"
#include "Logger.h"

#include <atomic>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

namespace opentelemetry::php::coordinator {

class CoordinatorConfigurationReaderTest : public ::testing::Test {
protected:
    std::shared_ptr<Logger> logger_ = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{});
    std::shared_ptr<CoordinatorConfigurationProvider> provider_ = std::make_shared<CoordinatorConfigurationProvider>(logger_);
};

TEST_F(CoordinatorConfigurationReaderTest, EveryReaderGetsEachRevisionOnce) {
    CoordinatorConfigurationReader a(logger_, provider_);
    CoordinatorConfigurationReader b(logger_, provider_);
    int callsA = 0;
    int callsB = 0;
    a.addConfigUpdateWatcher([&](auto const &) { ++callsA; });
    b.addConfigUpdateWatcher([&](auto const &) { ++callsB; });

    // the provider starts at revision 1, so the first check of every reader reports the initial state
    EXPECT_TRUE(a.triggerUpdateIfChanged());
    EXPECT_FALSE(a.triggerUpdateIfChanged());
    EXPECT_EQ(callsA, 1);
    EXPECT_EQ(callsB, 0); // reader a does not update reader b

    EXPECT_TRUE(b.triggerUpdateIfChanged());
    EXPECT_EQ(callsB, 1);

    provider_->storeConfigFiles({{"file", "content"}});
    EXPECT_TRUE(b.triggerUpdateIfChanged());
    EXPECT_FALSE(b.triggerUpdateIfChanged());
    EXPECT_EQ(callsB, 2);
    EXPECT_EQ(callsA, 1); // a has not checked yet

    EXPECT_TRUE(a.triggerUpdateIfChanged());
    EXPECT_EQ(callsA, 2);
}

TEST_F(CoordinatorConfigurationReaderTest, DestroyedReaderIsNeverNotified) {
    auto a = std::make_unique<CoordinatorConfigurationReader>(logger_, provider_);
    CoordinatorConfigurationReader b(logger_, provider_);
    bool aNotified = false;
    int callsB = 0;
    a->addConfigUpdateWatcher([&](auto const &) { aNotified = true; });
    b.addConfigUpdateWatcher([&](auto const &) { ++callsB; });
    a.reset();

    provider_->storeConfigFiles({{"file", "content"}});
    EXPECT_TRUE(b.triggerUpdateIfChanged());
    EXPECT_FALSE(aNotified);
    EXPECT_EQ(callsB, 1);
}

TEST_F(CoordinatorConfigurationReaderTest, ReaderIsNotifiedOnItsOwnThreadOnly) {
    constexpr int threadsCount = 6;
    std::atomic<bool> stop{false};
    std::atomic<int> wrongThread{0};
    std::atomic<int> notifications{0};

    std::thread writer([&] {
        for (int i = 0; i < 200 && !stop; ++i) {
            provider_->storeConfigFiles({{"file", std::to_string(i)}});
            std::this_thread::yield();
        }
    });

    std::vector<std::thread> readers;
    for (int t = 0; t < threadsCount; ++t) {
        readers.emplace_back([&] {
            const auto self = std::this_thread::get_id();
            // short lived thread: the reader and its watcher die with it
            CoordinatorConfigurationReader reader(logger_, provider_);
            reader.addConfigUpdateWatcher([&](auto const &) {
                ++notifications;
                if (std::this_thread::get_id() != self) {
                    ++wrongThread;
                }
            });
            for (int i = 0; i < 300; ++i) {
                reader.triggerUpdateIfChanged();
                std::this_thread::yield();
            }
        });
    }
    for (auto &r : readers) {
        r.join();
    }
    stop = true;
    writer.join();

    EXPECT_EQ(wrongThread.load(), 0);
    EXPECT_GE(notifications.load(), threadsCount); // at least the initial revision for every reader
}

} // namespace opentelemetry::php::coordinator

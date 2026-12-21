#pragma once

#include "ForkableInterface.h"
#include "LoggerInterface.h"
#include "LoggerSinkInterface.h"
#include "LogFeature.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>


namespace opentelemetry::php {

class LoggerSinkFile : public LoggerSinkInterface {
public:
    LogLevel getLevel() const override;
    void setLevel(LogLevel) override;
    void writeLog(std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process) const override;
    bool reopen(std::string fileName);
    void lockForFork() override;
    void unlockAfterFork() override;

private:
    std::atomic<LogLevel> level_ = LogLevel::logLevel_off;
    int fd_ = -1;
    std::string openedFilePath_;
    mutable std::mutex mutex_; // protects fd_ and openedFilePath_: reopen() can run on a thread other than the one writing (ZTS)
};

class LoggerSinkStdErr : public LoggerSinkInterface {
public:
    LogLevel getLevel() const override;
    void setLevel(LogLevel) override;
    void writeLog(std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process) const override;
private:
    std::atomic<LogLevel> level_ = LogLevel::logLevel_off;
};

class LoggerSinkSysLog : public LoggerSinkInterface {
public:
    LogLevel getLevel() const override;
    void setLevel(LogLevel) override;
    void writeLog(std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process) const override;
private:
    std::atomic<LogLevel> level_ = LogLevel::logLevel_warning;
};

class Logger : public LoggerInterface, public ForkableInterface {
public:
    Logger(std::vector<std::shared_ptr<LoggerSinkInterface>> sinks) {
        auto initial = std::make_shared<const sinks_t>(std::move(sinks));
        sinks_.store(initial.get(), std::memory_order_release);
        retained_.push_back(std::move(initial));
    }

    void printf(LogLevel level, const char *format, ...) const override;
    void log(LogLevel level, const std::string &message) const override;

    bool doesMeetsLevelCondition(LogLevel level) const override;
    bool doesFeatureMeetsLevelCondition(LogLevel level, LogFeature feature) const override;

    void attachSink(std::shared_ptr<LoggerSinkInterface> sink);

    LogLevel getMaxLogLevel() const override;

    void setLogFeatures(std::unordered_map<opentelemetry::php::LogFeature, LogLevel> features) override;

    void prefork() final;
    void postfork(bool child) final;
    ForkOrder forkOrder() const final {
        return ForkOrder::Outermost;
    }

private:
    std::string getFormattedTime() const;
    std::string getFormattedProcessData() const;
    using sinks_t = std::vector<std::shared_ptr<LoggerSinkInterface>>;
    using features_t = std::unordered_map<opentelemetry::php::LogFeature, LogLevel>;

    // The sinks and the features are immutable snapshots that are replaced as a whole. The previous ones are not freed (retained_), so readers need no lock and no reference count,
    // and std::atomic<std::shared_ptr>, whose internal lock a forked child could inherit locked, is not used. They change rarely (a new sink, a configuration update).
    std::atomic<const sinks_t *> sinks_{nullptr};
    std::atomic<const features_t *> features_{nullptr};
    std::mutex updateMutex_; // serializes the updates, also held across fork
    std::vector<std::shared_ptr<const void>> retained_;
    std::vector<std::shared_ptr<const features_t>> retainedFeatures_; // the distinct sets of features set so far, bounded by the number of different configurations

    // Writers to the sinks run without a lock. A fork waits until the writes in progress are finished (a child must not inherit a lock held inside a sink, e.g. by syslog())
    // and holds the new ones back until it is done. A counter and a flag, not a mutex: nothing that a forked child could inherit locked.
    mutable std::atomic<int> writesInProgress_{0};
    mutable std::atomic<bool> forkInProgress_{false};
    void beginWrite() const;
    struct WriteScope {
        explicit WriteScope(Logger const &logger) : logger_(logger) {
            logger_.beginWrite();
        }
        ~WriteScope() {
            logger_.writesInProgress_.fetch_sub(1, std::memory_order_release);
        }
        Logger const &logger_;
    };
};
}

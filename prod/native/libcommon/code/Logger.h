#pragma once

#include "ForkableInterface.h"
#include "LoggerInterface.h"
#include "LoggerSinkInterface.h"
#include "LogFeature.h"
#include "SpinLock.h"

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
    Logger(std::vector<std::shared_ptr<LoggerSinkInterface>> sinks) : sinks_(std::make_shared<const sinks_t>(std::move(sinks))) {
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
    // replaced as a whole (copy on write) by attachSink(), so that logging does not need a lock around the sinks
    std::atomic<std::shared_ptr<const sinks_t>> sinks_;
    std::mutex attachSinkMutex_;
    // replaced as a whole (copy on write): config updates can come from any thread while other threads are logging (ZTS)
    std::atomic<std::shared_ptr<const std::unordered_map<opentelemetry::php::LogFeature, LogLevel>>> features_;
};
}

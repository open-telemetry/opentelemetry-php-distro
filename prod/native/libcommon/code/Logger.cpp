#include "Logger.h"

#include <thread>
#include "CommonUtils.h"

#include <chrono>
#include <sys/syscall.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>

namespace opentelemetry::php {

using namespace std::string_literals;

void Logger::setLogFeatures(std::unordered_map<opentelemetry::php::LogFeature, LogLevel> features) {
    std::lock_guard<std::mutex> lock(updateMutex_);
    // Called on the start of every thread: the snapshots are kept for good, so an already known set of features is reused instead of adding another one
    for (auto const &known : retainedFeatures_) {
        if (*known == features) {
            features_.store(known.get(), std::memory_order_release);
            return;
        }
    }
    auto newFeatures = std::make_shared<const features_t>(std::move(features));
    retainedFeatures_.push_back(newFeatures);
    features_.store(newFeatures.get(), std::memory_order_release);
}

bool Logger::doesFeatureMeetsLevelCondition(LogLevel level, LogFeature feature) const {
    auto const *features = features_.load(std::memory_order_acquire);
    if (!features || features->empty()) {
        return doesMeetsLevelCondition(level);
    }

    {
        auto found = features->find(feature);
        if (found != std::end(*features)) {
            return level <= found->second;
        }
    }

    auto found = features->find(LogFeature::ALL);
    if (found != std::end(*features)) {
        return level <= found->second;
    }

    return false;
}

LogLevel Logger::getMaxLogLevel() const {
    auto maxLevel = LogLevel::logLevel_off;
    auto const *sinks = sinks_.load(std::memory_order_acquire);
    for (auto const &sink : *sinks) {
        maxLevel = std::max(sink->getLevel(), maxLevel);
    }
    return maxLevel;
}

bool Logger::doesMeetsLevelCondition(LogLevel level) const {
    auto maxLevel = LogLevel::logLevel_off;
    auto const *sinks = sinks_.load(std::memory_order_acquire);
    for (auto const &sink : *sinks) {
        maxLevel = std::max(sink->getLevel(), maxLevel);
    }
    return level <= maxLevel;
}

void Logger::beginWrite() const {
    // sequentially consistent: this and prefork() are a store/load handshake (each side writes its variable, then reads the other one), weaker orderings allow both to miss each other
    for (;;) {
        while (forkInProgress_.load()) {
            std::this_thread::yield();
        }
        writesInProgress_.fetch_add(1);
        if (!forkInProgress_.load()) {
            return;
        }
        writesInProgress_.fetch_sub(1); // a fork started in between
    }
}

void Logger::prefork() {
    updateMutex_.lock();
    forkInProgress_.store(true);
    while (writesInProgress_.load() != 0) {
        std::this_thread::yield();
    }
    for (auto const &sink : *sinks_.load(std::memory_order_acquire)) {
        sink->lockForFork();
    }
}

void Logger::postfork(bool child) {
    auto const *sinks = sinks_.load(std::memory_order_acquire);
    for (auto it = sinks->rbegin(); it != sinks->rend(); ++it) {
        (*it)->unlockAfterFork();
    }
    if (child) {
        // a writer that backed out of beginWrite() can have the counter raised for a moment when fork() happens; its thread does not exist in the child
        writesInProgress_.store(0);
    }
    forkInProgress_.store(false);
    updateMutex_.unlock();
}

void Logger::attachSink(std::shared_ptr<LoggerSinkInterface> sink) {
    std::lock_guard<std::mutex> lock(updateMutex_);
    auto sinks = std::make_shared<sinks_t>(*sinks_.load(std::memory_order_acquire));
    sinks->emplace_back(std::move(sink));
    retained_.push_back(sinks);
    sinks_.store(sinks.get(), std::memory_order_release);
}

void Logger::printf(LogLevel level, const char *format, ...) const {
    // opened before the time is formatted (gmtime_r takes a libc lock): prefork() waits for this thread, so a child cannot inherit that lock held
    WriteScope writeScope(*this);

    va_list args;
    va_start(args, format);
    auto msg = opentelemetry::utils::stringVPrintf(format, args);
    va_end(args);

    std::string output = "[OTEL] "s;
    output.append(getFormattedTime());
    output.append(" ");

    size_t indexOfProcessData = output.length();
    output.append(getFormattedProcessData());

    size_t indexOfLogLevel = output.length();
    output.append(" [");
    output.append(getLogLevelName(level));
    output.append("] ");

    size_t indexOfMessage = output.length();
    output.append(std::move(msg));

    output.push_back('\n');

    auto outputSv = std::string_view{output};

    auto msgSv = outputSv.substr(indexOfMessage, output.length() - indexOfMessage - 1);
    auto timeSv = outputSv.substr(0, indexOfProcessData - 1);
    auto processSv = outputSv.substr(indexOfProcessData, indexOfLogLevel - indexOfProcessData);
    auto levelSv = outputSv.substr(indexOfLogLevel + 1, indexOfMessage - indexOfLogLevel - 2);

    for (auto const &sink : *sinks_.load(std::memory_order_acquire)) {
        if (sink->getLevel() < level) {
            continue;
        }
        sink->writeLog(output, msgSv, timeSv, levelSv, processSv);
    }
}

void Logger::log(LogLevel level, const std::string &message) const {
    WriteScope writeScope(*this); // see printf()

    std::string output = "[OTEL] "s;
    output.append(getFormattedTime());
    output.append(" ");

    size_t indexOfProcessData = output.length();
    output.append(getFormattedProcessData());

    size_t indexOfLogLevel = output.length();
    output.append(" [");
    output.append(getLogLevelName(level));
    output.append("] ");

    size_t indexOfMessage = output.length();
    output.append(message);

    output.push_back('\n');

    auto outputSv = std::string_view{output};

    auto msgSv = outputSv.substr(indexOfMessage, output.length() - indexOfMessage - 1);
    auto timeSv = outputSv.substr(0, indexOfProcessData - 1);
    auto processSv = outputSv.substr(indexOfProcessData, indexOfLogLevel - indexOfProcessData);
    auto levelSv = outputSv.substr(indexOfLogLevel + 1, indexOfMessage - indexOfLogLevel - 2);

    for (auto const &sink : *sinks_.load(std::memory_order_acquire)) {
        if (sink->getLevel() < level) {
            continue;
        }
        sink->writeLog(output, msgSv, timeSv, levelSv, processSv);
    }
}

std::string Logger::getFormattedTime() const {
    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);

    auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch());
    int64_t mircros = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch() - seconds).count();
    struct tm buf;
    gmtime_r(&nowTime, &buf);
    return opentelemetry::utils::stringPrintf("[%4.4d-%2.2d-%2.2d %2.2d:%2.2d:%2.2d.%6.6d UTC]", buf.tm_year + 1900, buf.tm_mon + 1, buf.tm_mday, buf.tm_hour, buf.tm_min, buf.tm_sec, mircros);
}

std::string Logger::getFormattedProcessData() const {
    std::string data;
    data.append("[");
    data.append(std::to_string(getpid()));
    data.append("/");
    auto tid = syscall( SYS_gettid );
    data.append(std::to_string(tid));

    data.append("]");
    return data;
}


LogLevel LoggerSinkStdErr::getLevel() const {
    return level_;
}

void LoggerSinkStdErr::setLevel(LogLevel level) {
    level_ = level;
}


void LoggerSinkStdErr::writeLog(std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process) const {
    // mt-safe (multithread)
    [[maybe_unused]] auto rv = ::write(STDERR_FILENO, formattedOutput.c_str(), formattedOutput.length());
}

LogLevel LoggerSinkSysLog::getLevel() const {
    return level_;
}

void LoggerSinkSysLog::setLevel(LogLevel level) {
    level_ = level;
}


void LoggerSinkSysLog::writeLog(std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process) const {
    // mt-safe (multithread)
    ::syslog(LOG_ALERT, PRsv, PRsvArg(formattedOutput));
}

LogLevel LoggerSinkFile::getLevel() const {
    return level_;
}

void LoggerSinkFile::setLevel(LogLevel level) {
    level_ = level;
}


void LoggerSinkFile::writeLog(std::string const &formattedOutput, std::string_view message, std::string_view time, std::string_view level, std::string_view process) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ < 0) {
        return;
    }
    [[maybe_unused]] auto rv = ::write(fd_, formattedOutput.c_str(), formattedOutput.length());
}

void LoggerSinkFile::lockForFork() {
    mutex_.lock();
}

void LoggerSinkFile::unlockAfterFork() {
    mutex_.unlock();
}

//TODO note, in case of fork each worker can have different fd (and different log name) opened. Consided shm sync.
bool LoggerSinkFile::reopen(std::string fileName) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (openedFilePath_ == fileName) {
        return true;
    }

    if (fd_ >= 0) {
        close(fd_);
        openedFilePath_.clear();
    }

    fd_ = open(fileName.c_str(), O_APPEND | O_CREAT | O_WRONLY, S_IRWXU | S_IRWXG);
    if (fd_ >=0) {
        openedFilePath_ = std::move(fileName);
        return true;
    }
    return false;
}

}
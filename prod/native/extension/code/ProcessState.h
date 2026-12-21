#pragma once

#include <functional>
#include <memory>

namespace opentelemetry::php {

class LoggerInterface;
class ForkableInterface;
class ForkableRegistry;
class SharedMemoryState;
struct ConfigurationSnapshot;
namespace transport {
class HttpTransportAsyncInterface;
}
namespace config {
class OptionValueProvider;
}
namespace coordinator {
class CoordinatorConfigurationProvider;
class CoordinatorSharedDataQueue;
class ChunkedMessageProcessor;
class WorkerRegistrar;
} // namespace coordinator

// State shared by all threads of the process (in NTS there is only one thread). Created once per process by ensure(), read-only after that.
class ProcessState {
public:
    // Creates the process state on first call (logger, coordinator queue/config provider, forks coordinator process) and returns it on every call.
    // NTS: called from GINIT. ZTS: called from GINIT of the main thread (before MINIT); later calls from other threads return the existing state.
    static std::shared_ptr<ProcessState> ensure();

    // Releases the process-wide reference. Objects stay alive as long as thread globals hold them.
    static void processShutdown();

    // Sets process environment variables the OTel SDK reads (once per process; again in a forked child, which may have cleared the environment). Must not be done from PHP putenv(): the environment is shared by all threads
    // and PHP's putenv() is undone at the end of each request, which races with SDK reads in other threads. Call only when the extension is active.
    static void setSdkEnvironment();

    // The logger as a forkable, available without a thread context (fork handlers can run on a thread that is not a PHP thread). Takes no lock, so it is safe to call
    // from a fork handler while ensure() is running. Null before the first ensure(). The logger is never destroyed.
    static ForkableInterface *loggerForkable();

    // Fork protocol for the mutexes of the process state: locked before fork() and unlocked after it, in the parent and in the child, so that a child does not inherit them locked
    // by a thread that does not exist there. The thread that runs ensure() already holds processStateMutex when it forks the coordinator, so for that thread it is not locked again.
    static void lockForFork();
    static void unlockAfterFork();

    std::shared_ptr<LoggerInterface> logger_;
    std::function<void(ConfigurationSnapshot const &)> loggerConfigUpdateFunc_;
    std::shared_ptr<coordinator::CoordinatorSharedDataQueue> sharedDataQueue_;
    std::shared_ptr<coordinator::CoordinatorConfigurationProvider> coordinatorConfigProvider_;
    std::shared_ptr<config::OptionValueProvider> optionValueProvider_;

    // Shared with the coordinator process (created before the fork).
    std::shared_ptr<SharedMemoryState> sharedMemory_;

    // Created after the coordinator process is forked, so only the worker side has them. All threads send to the coordinator through one processor
    // (message ids must be unique per sender process).
    std::shared_ptr<coordinator::ChunkedMessageProcessor> processor_;
    std::shared_ptr<transport::HttpTransportAsyncInterface> httpTransportAsync_;
    std::shared_ptr<coordinator::WorkerRegistrar> workerRegistrar_;
    std::shared_ptr<ForkableRegistry> forkableRegistry_; // forkables that exist once per process; per-thread ones live in AgentGlobals

    pid_t creatorProcessId_ = 0;

private:
    ProcessState() = default;
};

} // namespace opentelemetry::php

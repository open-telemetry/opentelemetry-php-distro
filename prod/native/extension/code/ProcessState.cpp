#include "ProcessState.h"

#include "AutoZval.h"
#include "CommonUtils.h"
#include "ConfigurationSnapshot.h"
#include "Logger.h"
#include "PhpBridge.h"
#include "PhpBridgeInterface.h"
#include "ForkableRegistry.h"
#include "ResourceDetector.h"
#include "SharedMemoryState.h"
#include "SigSegvHandler.h"
#include "VendorCustomizationsInterface.h"
#include "config/OptionValueProvider.h"
#include "coordinator/CoordinatorConfigurationProvider.h"
#include "coordinator/CoordinatorProcess.h"
#include "coordinator/CoordinatorSharedDataQueue.h"
#include "coordinator/CoordinatorTelemetrySignalsSender.h"
#include "coordinator/WorkerRegistrar.h"
#include "os/OsUtils.h"

#include <main/php.h>
#include <main/php_ini.h>

#include <atomic>
#include <mutex>
#include <vector>
#include <string.h>
#include <unistd.h>

namespace opentelemetry::php {

namespace {

std::mutex processStateMutex;
std::mutex sdkEnvironmentMutex;
// ensure() forks the coordinator while it holds processStateMutex, the fork handlers must not lock it again on that thread
thread_local bool inEnsure = false;
thread_local bool forkLockedProcessStateMutex = false;
std::shared_ptr<ProcessState> processState;
// Set only in the coordinator process (a fork of the creator): it has no PHP threads and must not wait for the environment lock of a thread that does not exist there.
// Every other process, including the forked workers of a threaded web server, takes the lock.
std::atomic<bool> inCoordinatorProcess{false};
// Read by the fork handlers without processStateMutex (ensure() forks while holding it) and without an internal lock (std::atomic<std::shared_ptr> has one that a forked child could inherit locked).
// The loggers are never destroyed, so the pointer stays valid; there is one per module initialization.
std::atomic<ForkableInterface *> loggerForkableForFork{nullptr};
std::vector<std::shared_ptr<ForkableInterface>> &retainedLoggers() {
    static auto *loggers = new std::vector<std::shared_ptr<ForkableInterface>>();
    return *loggers;
}

void forkCoordinatorProcess(std::shared_ptr<LoggerInterface> logger, std::function<void(ConfigurationSnapshot const &)> loggerConfigUpdateFunc, std::shared_ptr<coordinator::CoordinatorSharedDataQueue> shareDataQueue, std::shared_ptr<config::OptionValueProvider> optionValueProvider, std::shared_ptr<coordinator::CoordinatorConfigurationProvider> coordinatorConfigProvider, std::shared_ptr<PhpBridgeInterface> phpBridge, std::shared_ptr<SharedMemoryState> sharedMemory) {
    auto parentProcessId = getpid();
    auto processId = fork();
    if (processId < 0) {
        if (logger) {
            ELOG_DEBUG(logger, COORDINATOR, "CoordinatorProcess: fork() failed: {} ({})", strerror(errno), errno);
        }
    } else if (processId == 0) {
        ELOG_DEBUG(logger, COORDINATOR, "CoordinatorProcess starting collector process");
        inCoordinatorProcess = true;
        registerSigSegvHandler(logger.get());

        auto resourceDetector = std::make_shared<ResourceDetector>(std::move(phpBridge));

        { // destroyed before std::exit() below, which does not run destructors of automatic objects (e.g. the flush of the HTTP transport)
            coordinator::CoordinatorProcess coordinatorProcess(parentProcessId, processId, logger, loggerConfigUpdateFunc, ::getVendorCustomizations ? ::getVendorCustomizations() : nullptr, optionValueProvider, std::move(shareDataQueue), coordinatorConfigProvider, std::move(resourceDetector));
            coordinatorProcess.setSharedMemoryState(std::move(sharedMemory));
            coordinatorProcess.start();
        }
        ELOG_DEBUG(logger, COORDINATOR, "CoordinatorProcess: collector process is going to finish");
        std::exit(0);
    } else {
        if (logger) {
            ELOG_DEBUG(logger, COORDINATOR, "CoordinatorProcess parent process continues initialization");
        }
    }
}

} // namespace

std::shared_ptr<ProcessState> ProcessState::ensure() {
    std::lock_guard<std::mutex> lock(processStateMutex);
    struct InEnsureScope {
        InEnsureScope() { inEnsure = true; }
        ~InEnsureScope() { inEnsure = false; }
    } inEnsureScope;
    if (processState) {
        return processState;
    }

    std::shared_ptr<ProcessState> state(new ProcessState());

    auto logSinkStdErr = std::make_shared<LoggerSinkStdErr>();
    auto logSinkSysLog = std::make_shared<LoggerSinkSysLog>();
    auto logSinkFile = std::make_shared<LoggerSinkFile>();

    auto logger = std::make_shared<Logger>(std::vector<std::shared_ptr<LoggerSinkInterface>>{logSinkStdErr, logSinkSysLog, logSinkFile});
    state->logger_ = logger;
    retainedLoggers().push_back(logger);
    loggerForkableForFork.store(logger.get(), std::memory_order_release);

    state->loggerConfigUpdateFunc_ = [logger = state->logger_, stderrsink = logSinkStdErr, syslogsink = logSinkSysLog, filesink = logSinkFile](ConfigurationSnapshot const &cfg) {
        stderrsink->setLevel(cfg.log_level_stderr);
        syslogsink->setLevel(cfg.log_level_syslog);
        if (filesink) {
            if (cfg.log_file.empty()) {
                filesink->setLevel(LogLevel::logLevel_off);
            } else {
                filesink->setLevel(cfg.log_level_file);
                filesink->reopen(opentelemetry::utils::getParameterizedString(cfg.log_file));
            }
        }

        logger->setLogFeatures(opentelemetry::utils::parseLogFeatures(logger, cfg.log_features));
    };

    ELOGF_DEBUG(state->logger_, MODULE, "%s: process state creation; parent PID: %d", __FUNCTION__, static_cast<int>(opentelemetry::osutils::getParentProcessId()));

    state->sharedDataQueue_ = std::make_shared<coordinator::CoordinatorSharedDataQueue>(state->logger_);
    state->coordinatorConfigProvider_ = std::make_shared<coordinator::CoordinatorConfigurationProvider>(state->logger_);

    state->optionValueProvider_ = std::make_shared<config::OptionValueProvider>([](std::string_view iniName) -> std::optional<std::string> {
        // The value belongs to the process-wide INI hash shared by all threads: it is copied without touching its reference count (not atomic), which AutoZval would do
        auto val = cfg_get_entry(iniName.data(), iniName.length());
        if (!val || Z_TYPE_P(val) != IS_STRING) {
            return std::nullopt;
        }

        return std::string(Z_STRVAL_P(val), Z_STRLEN_P(val));
    },
    [](std::string_view name) -> std::optional<std::string> {
        // PHP changes the environment of the process (putenv(), restoring it after a request) from any thread under this lock, getenv() has to take it as well.
        const bool lock = !inCoordinatorProcess.load();
        if (lock) {
            tsrm_env_lock();
        }
        const char *value = ::getenv(std::string(name).c_str());
        std::optional<std::string> result = value ? std::optional<std::string>(value) : std::nullopt;
        if (lock) {
            tsrm_env_unlock();
        }
        return result;
    });

    // Created before the fork, so that the coordinator process shares it.
    state->sharedMemory_ = std::make_shared<SharedMemoryState>();
    state->creatorProcessId_ = ::getpid();

    // The coordinator process gets its own bridge instance; the one used by thread globals is created per thread.
    forkCoordinatorProcess(state->logger_, state->loggerConfigUpdateFunc_, state->sharedDataQueue_, state->optionValueProvider_, state->coordinatorConfigProvider_, std::make_shared<PhpBridge>(state->logger_), state->sharedMemory_);

    state->processor_ = std::make_shared<coordinator::ChunkedMessageProcessor>(state->logger_, state->sharedDataQueue_, [](const std::span<const std::byte>) {});
    auto sendPayload = [processor = state->processor_](std::string const &payload) { return processor->sendPayload(payload); };
    state->httpTransportAsync_ = std::make_shared<coordinator::CoordinatorTelemetrySignalsSender>(state->logger_, sendPayload, [processor = state->processor_]() { return processor->queuedMessages(); });
    state->workerRegistrar_ = std::make_shared<coordinator::WorkerRegistrar>(state->logger_, sendPayload);
    state->forkableRegistry_ = std::make_shared<ForkableRegistry>();
    state->forkableRegistry_->registerForkable(state->workerRegistrar_);
    state->forkableRegistry_->registerForkable(logger);

    processState = std::move(state);
    return processState;
}

ForkableInterface *ProcessState::loggerForkable() {
    return loggerForkableForFork.load(std::memory_order_acquire);
}

void ProcessState::setSdkEnvironment() {
    // Once per process. A forked worker is a new process that may have lost the variable: PHP-FPM clears the environment of its workers (clear_env)
    // after MINIT, so this is also called from RINIT. The variable is written only when it is missing, so a process that inherited it (Apache children)
    // does not call setenv while its other threads may already be reading the environment.
    static std::atomic<pid_t> pidOfLastCheck{0}; // read without the mutex: this is called in every request
    const pid_t currentPid = ::getpid();
    if (pidOfLastCheck.load(std::memory_order_acquire) == currentPid) {
        return;
    }
    std::lock_guard<std::mutex> lock(sdkEnvironmentMutex);
    if (pidOfLastCheck.load(std::memory_order_relaxed) == currentPid) {
        return;
    }
    tsrm_env_lock();
    const char *current = ::getenv("OTEL_PHP_AUTOLOAD_ENABLED");
    if (current == nullptr || std::string_view(current) != "true") {
        ::setenv("OTEL_PHP_AUTOLOAD_ENABLED", "true", 1);
    }
    tsrm_env_unlock();
    pidOfLastCheck.store(currentPid, std::memory_order_release);
}

void ProcessState::lockForFork() {
    if (!inEnsure) {
        processStateMutex.lock();
        forkLockedProcessStateMutex = true;
    }
    sdkEnvironmentMutex.lock();
}

void ProcessState::unlockAfterFork() {
    sdkEnvironmentMutex.unlock();
    if (forkLockedProcessStateMutex) {
        forkLockedProcessStateMutex = false;
        processStateMutex.unlock();
    }
}

void ProcessState::processShutdown() {
    std::lock_guard<std::mutex> lock(processStateMutex);
    if (processState && processState->creatorProcessId_ == ::getpid()) {
        processState->sharedMemory_->markCreatorModuleShutDown();
    }
    processState.reset();
}

} // namespace opentelemetry::php

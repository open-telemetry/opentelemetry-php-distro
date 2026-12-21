#include "ForkHandler.h"

#ifndef _WINDOWS
#include <pthread.h>
#include <mutex>
#include <errno.h>

#include "os/OsUtils.h"
#include "LoggerInterface.h"
#include "ModuleGlobals.h"
#include "ForkableRegistry.h"
#include "Hooking.h"
#include "ProcessState.h"

namespace opentelemetry::php {

// pthread_atfork callbacks run on whichever thread calls fork(), which is not necessarily a PHP thread.
#ifdef ZTS
static bool hasThreadGlobals() {
    // OTEL_G() needs the TSRM context of the calling thread
    return tsrm_get_ls_cache() != nullptr && OTEL_G(globals) != nullptr;
}
#else
static bool hasThreadGlobals() {
    return OTEL_G(globals) != nullptr;
}
#endif

// The logger is locked even when fork() is called by a thread that has no PHP thread globals; remembered per thread to unlock the same instance
static thread_local ForkableInterface *loggerLockedByThisThread = nullptr;

static void beforeForkImpl() {
    if (!hasThreadGlobals()) {
        loggerLockedByThisThread = ProcessState::loggerForkable();
        if (loggerLockedByThisThread) {
            loggerLockedByThisThread->prefork();
        }
        return;
    }
    auto globals = OTEL_G(globals);
    ELOGF_NF_DEBUG(globals->logger_, "Before process fork (i.e., in parent context); its parent (i.e., grandparent) PID: %d", static_cast<int>(opentelemetry::osutils::getParentProcessId()));
    if (globals->forkableRegistry_) {
        globals->forkableRegistry_->preFork();
    }
    if (globals->processForkableRegistry_) {
        globals->processForkableRegistry_->preFork();
    }
}

static void afterForkInParentImpl() {
    if (!hasThreadGlobals()) {
        if (loggerLockedByThisThread) {
            loggerLockedByThisThread->postfork(false);
            loggerLockedByThisThread = nullptr;
        }
        return;
    }
    auto globals = OTEL_G(globals);
    if (globals->processForkableRegistry_) {
        globals->processForkableRegistry_->postFork(false);
    }
    ELOGF_NF_DEBUG(globals->logger_, "After process fork (in parent context)");
    if (globals->forkableRegistry_) {
        globals->forkableRegistry_->postFork(false);
    }
}

static void afterForkInChildImpl() {
    if (!hasThreadGlobals()) {
        if (loggerLockedByThisThread) {
            loggerLockedByThisThread->postfork(true);
            loggerLockedByThisThread = nullptr;
        }
        return;
    }
    auto globals = OTEL_G(globals);
    if (globals->processForkableRegistry_) {
        globals->processForkableRegistry_->postFork(true);
    }
    ELOGF_NF_DEBUG(globals->logger_, "After process fork (in child context); parent PID: %d", static_cast<int>(opentelemetry::osutils::getParentProcessId()));
    if (globals->forkableRegistry_) {
        globals->forkableRegistry_->postFork(true);
    }
}

// The mutexes of the process state are locked first and unlocked last: threads that hold them can log, so they must not wait for the logger lock that is taken later
static void beforeFork() {
    ProcessState::lockForFork();
    Hooking::getInstance().lockForFork();
    beforeForkImpl();
}

static void afterForkInParent() {
    afterForkInParentImpl();
    Hooking::getInstance().unlockAfterFork();
    ProcessState::unlockAfterFork();
}

static void afterForkInChild() {
    afterForkInChildImpl();
    Hooking::getInstance().unlockAfterFork();
    ProcessState::unlockAfterFork();
}

void registerCallbacksToHandleFork() {
    // pthread_atfork callbacks cannot be removed and MINIT can run again in the same process (Apache graceful restart)
    static std::once_flag registered;
    std::call_once(registered, [] {
        int retVal = pthread_atfork(beforeFork, afterForkInParent, afterForkInChild);
        if (retVal == 0) {
            ELOGF_NF_DEBUG(OTEL_GL(logger_), "Registered callbacks to log process fork");
        } else {
            ELOGF_NF_WARNING(OTEL_GL(logger_), "Failed to register callbacks to log process fork; return value: %d", retVal);
        }
    });
}

#else
void registerCallbacksToHandleFork() {
}
#endif
}

#include "otel_distro_version.h"
#include "LoggerInterface.h"
#include "ModuleGlobals.h"
#include "CommonUtils.h"
#include "os/StackTraceCapture.h"


#include <atomic>
#include <signal.h>

namespace opentelemetry::php {

namespace signalHandlerData {
typedef void (*OsSignalHandler)(int);
static OsSignalHandler oldSigSegvHandler = nullptr;
// The loggers are never destroyed. The handler cannot use OTEL_G(): it needs the thread's PHP context, which a crashed non-PHP thread (or a thread whose globals are gone) does not have.
static std::atomic<opentelemetry::php::LoggerInterface *> logger{nullptr};
} // namespace signalHandlerData

void SigSegvHandler(int signalId) {
#ifdef __OTEL_LIBC_MUSL__
#define LIBC_IMPL "musl"
#else
#define LIBC_IMPL "glibc"
#endif

    // Restored first: if anything below faults again, the process ends with a core dump instead of entering this handler again
    if (signalHandlerData::oldSigSegvHandler) {
        signal(signalId, signalHandlerData::oldSigSegvHandler);
    } else {
        signal(signalId, SIG_DFL);
    }

    if (auto *logger = signalHandlerData::logger.load()) {
        auto output = opentelemetry::osutils::getStackTrace(0);
        ELOGF_NF_CRITICAL(logger, "Received signal %d. Agent version: " OTEL_DISTRO_VERSION " " LIBC_IMPL "\n%s", signalId, output.c_str());
    }

    /* Call the previous signal handler (or the default one) to have core dump generated... */
    raise(signalId);
}

void registerSigSegvHandler(opentelemetry::php::LoggerInterface * logger) {
    auto retval = signal(SIGSEGV, SigSegvHandler);
    if (retval == SIG_ERR) {
        ELOGF_NF_ERROR(logger, "Unable to set SIGSEGV handler. Errno: %d", errno);
        return;
    }
    signalHandlerData::logger.store(logger);
    // our own handler is installed already after another MINIT or in a fork of a process that registered it: it must not become the "previous" one
    if (retval != SigSegvHandler) {
        signalHandlerData::oldSigSegvHandler = retval;
    }
}

void unregisterSigSegvHandler() {
    struct sigaction current;
    if (sigaction(SIGSEGV, nullptr, &current) == 0 && current.sa_handler == SigSegvHandler) {
        signal(SIGSEGV, signalHandlerData::oldSigSegvHandler ? signalHandlerData::oldSigSegvHandler : SIG_DFL);
    }
    signalHandlerData::oldSigSegvHandler = nullptr;
    signalHandlerData::logger.store(nullptr);
}

} // namespace opentelemetry::php

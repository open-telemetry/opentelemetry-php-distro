#include "Hooking.h"

#include "ModuleGlobals.h"

#include "PhpBridge.h"
#include "PhpErrorData.h"

#include <memory>
#include <string_view>
#include "InternalFunctionInstrumentation.h"
#include "PeriodicTaskExecutor.h"
#include "RequestScope.h"
#include "InferredSpans.h"
#include "os/OsUtils.h"

#include <main/php_version.h>
#include <Zend/zend_API.h>
#include <Zend/zend_execute.h>
#include <Zend/zend_observer.h>

namespace opentelemetry::php {

#if PHP_VERSION_ID < 80100
void otel_observer_error_cb(int type, const char *error_filename, uint32_t error_lineno, zend_string *message) {
    std::string_view fileName = error_filename ? std::string_view{error_filename} : std::string_view{};
#else
void otel_observer_error_cb(int type, zend_string *error_filename, uint32_t error_lineno, zend_string *message) {
    std::string_view fileName = error_filename ? std::string_view{ZSTR_VAL(error_filename), ZSTR_LEN(error_filename)} : std::string_view{};
#endif
    std::string_view msg = message && ZSTR_VAL(message) ? std::string_view{ZSTR_VAL(message), ZSTR_LEN(message)} : std::string_view{};

    ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "otel_observer_error_cb type: {}, fn: {}:{}, msg: {} ED: {}", type, fileName, error_lineno, msg, static_cast<void const *>(EG(current_execute_data)));
    // reentrancy guard, per thread (ZTS)
    static thread_local bool errorHandling = false;
    if (errorHandling) {
        ELOG_WARNING(OTEL_G(globals)->logger_, HOOKS, "otel_observer_error_cb detected error handler loop, skipping error handler");
        return;
    }

    // we're looking if function (inside which error was thrown) is instrumented - if yes, w're skipping default error instrumentation and letting post hook to handler error.
    if (EG(current_execute_data)) {
        auto hash = getClassAndFunctionHashFromExecuteData(EG(current_execute_data));

        if (hash) {
            if (OTEL_G(globals)->logger_ && OTEL_G(globals)->logger_->doesMeetsLevelCondition(LogLevel::logLevel_debug)) {
                auto [cls, fun] = getClassAndFunctionName(EG(current_execute_data));
                ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "otel_observer_error_cb currentED: {} currentEXception: {} hash: 0x{:X} {}::{}", static_cast<void const *>(EG(current_execute_data)), static_cast<void const *>(EG(exception)), hash, cls, fun);
            }

            auto callbacks = reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->find(hash);
            if (callbacks) {
                ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "otel_observer_error_cb type: {}, fn: {}:{}, msg: {}. Skipping default error instrumentation because function is instrumented and error will be passed to posthook", type, fileName, error_lineno, msg);
                return;
            }
        } else {
            ELOG_WARNING(OTEL_G(globals)->logger_, HOOKS, "otel_observer_error_cb currentED: {} currentEXception: {} func null, msg: {}", static_cast<void const *>(EG(current_execute_data)), static_cast<void const *>(EG(exception)), msg);
        }
    }
    errorHandling = true;
    OTEL_G(globals)->requestScope_->handleError(type, fileName, error_lineno, msg, static_cast<bool>(EG(current_execute_data)));
    errorHandling = false;
}

// The hooks of zend_execute_internal and zend_interrupt_function are process-wide: once any thread has inferred spans enabled they are installed for all threads.
// In ZTS a thread that has inferred spans disabled in its own configuration must not be affected, so its calls go straight to the original functions.
#ifdef ZTS
static bool isInferredSpansEnabledForThisThread() {
    auto globals = OTEL_G(globals);
    return globals && globals->config_ && globals->config_->get().inferred_spans_enabled;
}
#else
static bool isInferredSpansEnabledForThisThread() {
    return true;
}
#endif

static void otel_interrupt_function(zend_execute_data *execute_data) {
    if (!isInferredSpansEnabledForThisThread()) {
        if (Hooking::getInstance().getOriginalZendInterruptFunction()) {
            Hooking::getInstance().getOriginalZendInterruptFunction()(execute_data);
        }
        return;
    }

    ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "{}: interrupt", __FUNCTION__);

    OTEL_G(globals)->inferredSpans_->attachBacktraceIfInterrupted();

    zend_try {
        if (Hooking::getInstance().getOriginalZendInterruptFunction()) {
            Hooking::getInstance().getOriginalZendInterruptFunction()(execute_data);
        }
    }
    zend_catch {
        ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "{}: original call error", __FUNCTION__);
    }
    zend_end_try();
}

static void otel_execute_internal(INTERNAL_FUNCTION_PARAMETERS) {
    if (!isInferredSpansEnabledForThisThread()) {
        if (Hooking::getInstance().getOriginalExecuteInternal()) {
            Hooking::getInstance().getOriginalExecuteInternal()(INTERNAL_FUNCTION_PARAM_PASSTHRU);
        } else {
            execute_internal(INTERNAL_FUNCTION_PARAM_PASSTHRU);
        }
        return;
    }

    zend_try {
        if (Hooking::getInstance().getOriginalExecuteInternal()) {
            Hooking::getInstance().getOriginalExecuteInternal()(INTERNAL_FUNCTION_PARAM_PASSTHRU);
        } else {
            execute_internal(INTERNAL_FUNCTION_PARAM_PASSTHRU);
        }
    }
    zend_catch {
        ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "{}: original call bailed out, re-raising", __FUNCTION__);
        // A bailout (a fatal error, the execution time limit) leaves the engine in a state that only the shutdown of the request can
        // deal with. Raise it again, so that the application behaves as it would without the agent.
        zend_bailout();
    }
    zend_end_try();

    OTEL_G(globals)->inferredSpans_->attachBacktraceIfInterrupted();
}

static zend_op_array *otel_compile_file(zend_file_handle *file_handle, int type) {
    std::string_view file = file_handle->opened_path ? std::string_view(ZSTR_VAL(file_handle->opened_path), ZSTR_LEN(file_handle->opened_path)) : std::string_view(ZSTR_VAL(file_handle->filename), ZSTR_LEN(file_handle->filename));

    if (OTEL_G(globals)->dependencyAutoLoaderGuard_->shouldDiscardFileCompilation(file)) {
        return nullptr;
    }

    zend_op_array *ret = nullptr;
    zend_try {
        if (Hooking::getInstance().getOriginalZendCompileFile()) {
            ret = Hooking::getInstance().getOriginalZendCompileFile()(file_handle, type);
        }
    }
    zend_catch {
        ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "{}: original call error", __FUNCTION__);
        ret = nullptr;
    }
    zend_end_try();
    return ret;
}

void Hooking::enableInferredSpansHooks() {
    if (inferredSpansHooksInstalled_.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard<std::mutex> lock(inferredSpansHooksMutex_);
    if (!inferredSpansHooksInstalled_.load(std::memory_order_relaxed)) {
        ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "Hooked into zend_execute_internal and zend_interrupt_function");
        // This can run in RINIT while other threads execute PHP (inferred spans enabled later, e.g. by remote configuration). The engine reads these plain pointers without synchronization, which is formally a data race.
        // The pointers change once, from the original value to our hook, and the aligned pointer store is atomic on x86-64 and arm64 (the latter is not tested), so a reader sees the old or the new value; the atomic store avoids a torn one.
        auto *const executeInternalHook = &otel_execute_internal;
        auto *const interruptFunctionHook = &otel_interrupt_function;
        __atomic_store(&zend_execute_internal, &executeInternalHook, __ATOMIC_RELEASE);
        __atomic_store(&zend_interrupt_function, &interruptFunctionHook, __ATOMIC_RELEASE);
        inferredSpansHooksInstalled_.store(true, std::memory_order_release);
    }
}

void Hooking::replaceHooks(bool enableInferredSpansHook, bool enableDepenecyAutoloaderGuard) {
    zend_observer_error_register(otel_observer_error_cb);

    if (enableInferredSpansHook) {
        enableInferredSpansHooks();
    }

    if (enableDepenecyAutoloaderGuard) {
        ELOG_DEBUG(OTEL_G(globals)->logger_, HOOKS, "Hooked into zend_compile_file, original ptr: {}, new ptr: {}", reinterpret_cast<void const *>(zend_compile_file), reinterpret_cast<void const *>(otel_compile_file));
        zend_compile_file = otel_compile_file;
    }
}

} // namespace opentelemetry::php

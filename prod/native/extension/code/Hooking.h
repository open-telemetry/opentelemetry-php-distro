#pragma once

#include <Zend/zend_execute.h>
#include <Zend/zend_types.h>

#include <atomic>
#include <mutex>

namespace opentelemetry::php {

class Hooking {
public:
    using zend_execute_internal_t = void (*)(zend_execute_data *execute_data, zval *return_value);
    using zend_interrupt_function_t = void (*)(zend_execute_data *execute_data);
    using zend_compile_file_t = zend_op_array *(*)(zend_file_handle *file_handle, int type);

    static Hooking &getInstance() {
        static Hooking instance;
        return instance;
    }

    // Zend hooks are process-wide. Original pointers are stored once per process (MINIT) and read by every thread from the hooks.
    void fetchOriginalHooks() {
        original_execute_internal_.store(zend_execute_internal, std::memory_order_release);
        original_zend_interrupt_function_.store(zend_interrupt_function, std::memory_order_release);
        original_zend_compile_file_.store(zend_compile_file, std::memory_order_release);
    }

    void restoreOriginalHooks() {
        {
            std::lock_guard<std::mutex> lock(inferredSpansHooksMutex_);
            inferredSpansHooksInstalled_.store(false, std::memory_order_release);
        }
        zend_execute_internal = original_execute_internal_.load(std::memory_order_acquire);
        zend_interrupt_function = original_zend_interrupt_function_.load(std::memory_order_acquire);
        zend_compile_file = original_zend_compile_file_.load(std::memory_order_acquire);
    }

    zend_execute_internal_t getOriginalExecuteInternal() {
        return original_execute_internal_.load(std::memory_order_acquire);
    }

    zend_interrupt_function_t getOriginalZendInterruptFunction() {
        return original_zend_interrupt_function_.load(std::memory_order_acquire);
    }

    zend_compile_file_t getOriginalZendCompileFile() {
        return original_zend_compile_file_.load(std::memory_order_acquire);
    }

    // Fork protocol, see ProcessState::lockForFork()
    void lockForFork() {
        inferredSpansHooksMutex_.lock();
    }
    void unlockAfterFork() {
        inferredSpansHooksMutex_.unlock();
    }

    void replaceHooks(bool enableInferredSpansHooks, bool enableDepenecyAutoloaderGuard);
    // Safe to call from any thread, any number of times (MINIT or RINIT, e.g. when inferred spans get enabled by remote config).
    void enableInferredSpansHooks();

private:
    Hooking(Hooking const &) = delete;
    void operator=(Hooking const &) = delete;
    Hooking() = default;

    std::atomic<zend_execute_internal_t> original_execute_internal_{nullptr};
    std::atomic<zend_interrupt_function_t> original_zend_interrupt_function_{nullptr};
    std::atomic<zend_compile_file_t> original_zend_compile_file_{nullptr};
    std::mutex inferredSpansHooksMutex_;
    std::atomic<bool> inferredSpansHooksInstalled_ = false; // read without the mutex: this is checked in every request // installed once per module initialization, by whichever thread comes first; cleared when the original hooks are restored
};

} // namespace opentelemetry::php
#include "ModuleGlobals.h"
#include "InternalFunctionInstrumentation.h"
#include "AutoZval.h"
#include "PhpBridge.h"
#include "WithSpanAttributes.h"
#include "AttrHooksStorage.h"
#include "LoggerInterface.h"
#include "Helpers.h"

#include "Zend/zend.h"
#include "Zend/zend_exceptions.h"
#include "Zend/zend_hash.h"
#include "Zend/zend_globals.h"
#include <Zend/zend_attributes.h>
#include <Zend/zend_observer.h>


#include "RequestScope.h"
#include "InstrumentedFunctionHooksStorage.h"
#include "PhpScoper.h"
#include "InferredSpans.h"

#include <array>
#include <algorithm>
#include <limits>
#include <atomic>
#include <optional>

namespace opentelemetry::php {

using namespace std::literals;

namespace {

// Process-wide state, deliberately outside of OTEL_GL: with ZTS the module globals exist per thread, while the observer is registered
// once per process, in MINIT.

/// Whether registerObserver() has registered our observer with the Zend observer API. It is written only in MINIT, before any other
/// thread exists, and only read afterwards. Without our own observer (the distro is disabled) the handlers that are in the observer slots
/// of functions belong to other extensions and must not be modified, see ensureObserved().
std::atomic<bool> observerRegistered{false};

} // namespace

// Forward declaration — defined later in this file.
void handleAndReleaseHookException(zend_object *exception);

/// Tells the inferred spans logic that a function with hooks starts (before its pre hooks) or finishes (before its post hooks).
/// On exit it ends the inferred spans started since the matching enter, so the instrumentation's post hook sees its own scope as the current one.
/// The returned guard keeps sampling suspended while the post hooks run, so no inferred span can be started between this call and the post hooks.
static std::optional<InferredSpans::SamplingSuspension> notifyInferredSpansHookedFunction(bool exiting) {
    if (!OTEL_GL(config_)->get().inferred_spans_enabled || !OTEL_GL(requestScope_)->isFunctional()) {
        return std::nullopt;
    }

    // suspended also while entering, so the notification itself is never sampled
    std::optional<InferredSpans::SamplingSuspension> suspension{std::in_place, *OTEL_GL(inferredSpans_)};

    try {
        AutomaticExceptionStateRestorer restorer;
        if (!OTEL_GL(bridge_)->callInferredSpansHookedFunction(exiting)) {
            ELOG_WARNING(OTEL_GL(logger_), INSTRUMENTATION, "Inferred spans notification about hooked function {} has failed", exiting ? "exit" : "enter");
        }
        handleAndReleaseHookException(EG(exception));
    } catch (std::exception const &e) {
        ELOG_ERROR(OTEL_GL(logger_), INSTRUMENTATION, "Unable to notify inferred spans about hooked function {}: '{}'", exiting ? "exit" : "enter", e.what());
    }
    if (!exiting) {
        return std::nullopt;
    }
    return suspension;
}

/// Logs a failure recorded by `evaluator`. With `oncePerFunction` it is logged only the first time for the function
/// (the declaration is the same on every call, so a hot function would otherwise flood the log); the flag lives in the
/// metadata, which is re-created on the first call of the function in every request.
static void reportAttributeEvaluationFailure(AttributeArgEvaluator const &evaluator, zend_execute_data *execute_data, WithSpanMetadata const &meta, bool oncePerFunction) {
    if (!evaluator.failure() || (oncePerFunction && meta.evalFailureReported)) {
        return;
    }
    if (oncePerFunction) {
        meta.evalFailureReported = true;
    }

    auto [cls, fn] = getClassAndFunctionName(execute_data);
    ELOG_WARNING(OTEL_GL(logger_), INSTRUMENTATION, "#[WithSpan]/#[SpanAttribute] argument evaluation failed for {}{}{}: {}", cls, cls.empty() ? "" : "::", fn, evaluator.failure()->message);
}

/// An exception of WithSpanHandler::pre() or ::post() is logged the first time for a function (in a request), the
/// next ones are dropped without a word: the handler that fails once keeps failing (the class is not there, a bug), and
/// a line per call of a hot function would flood the log. Something that is not an exception (exit()) stays pending.
static void handleWithSpanHandlerException(zend_execute_data *execute_data, bool isPre) {
    zend_object *exception = EG(exception);
    if (!exception || isExceptionMarker(exception) || !instanceof_function(exception->ce, zend_ce_throwable)) {
        return;
    }

    // the entry is only looked up when something failed
    auto meta = AttrHooksStorage::getInstance().find(execute_data->func);
    bool dummy = false;
    bool &reported = meta ? (isPre ? meta->handlerPreFailureReported : meta->handlerPostFailureReported) : dummy;
    if (meta && reported) {
        EG(exception) = nullptr;
        OBJ_RELEASE(exception);
        return;
    }
    if (meta) {
        reported = true;
    }
    handleAndReleaseHookException(exception);
}

/// Calls WithSpanHandler::pre(target, params, class, function, filename, lineno, span_args, attributes)
/// from the observer begin handler when #[WithSpan] is present.
static void callWithSpanHandlerPre(zend_execute_data *execute_data, WithSpanMetadata const &meta) {
    if (!OTEL_GL(requestScope_)->isFunctional()) {
        return;
    }

    bool scoped = OTEL_GL(config_)->get().scoped_deps_enabled;

    // Parameters 0-5: standard pre-hook arguments (same as callPreHook)
    std::array<AutoZval, 8> params;
    getScopeNameOrThis(params[0].get(), execute_data);
    getCallArguments(params[1].get(), execute_data);
    getFunctionDeclaringScope(params[2].get(), execute_data);
    getFunctionName(params[3].get(), execute_data);
    getFunctionDeclarationFileName(params[4].get(), execute_data);
    getFunctionDeclarationLineNo(params[5].get(), execute_data);

    // Parameter 6: span_args array {'name': ..., 'span_kind': ...}
    params[6].arrayInit();
    if (meta.spanName) {
        add_assoc_stringl(params[6].get(), "name", meta.spanName->c_str(), meta.spanName->length());
    }
    if (meta.spanKind) {
        add_assoc_long(params[6].get(), "span_kind", static_cast<zend_long>(*meta.spanKind));
    }

    // Parameter 7: attributes array — start with static attrs from #[WithSpan(attributes: [...])]
    params[7].arrayInit();

    // Static attributes from WithSpan::$attributes. Evaluating them can run userland code, see AttributeArgEvaluator.
    if (!meta.evaluationStopped && meta.hasStaticAttributes) {
        AttributeArgEvaluator evaluator;
        readWithSpanStaticAttributes(execute_data->func, evaluator, params[7].get());
        reportAttributeEvaluationFailure(evaluator, execute_data, meta, true);
        // the code that called exit() would run again on every call
        if (evaluator.stopped()) {
            meta.evaluationStopped = true;
        }
    }

    addParameterAttributeValues(execute_data, meta, params[7].get());
    addPropertyAttributeValues(execute_data, meta, params[7].get());

    constexpr std::string_view handlerPreUnscoped = "OpenTelemetry\\API\\Instrumentation\\WithSpanHandler::pre"sv;
    auto handlerName = scoped ? PHP_SCOPER_PREFIX "OpenTelemetry\\API\\Instrumentation\\WithSpanHandler::pre"sv : handlerPreUnscoped;

    AutoZval rv;
    try {
        AutomaticExceptionStateRestorer restorer;
        callMethod(nullptr, handlerName, params[0].get(), static_cast<int32_t>(params.size()), rv.get(), false);
        handleWithSpanHandlerException(execute_data, true);
    } catch (std::exception const &e) {
        ELOG_CRITICAL(OTEL_GL(logger_), INSTRUMENTATION, "callWithSpanHandlerPre exception: {}", e.what());
    }
}

/// Calls WithSpanHandler::post(target, params, result, exception)
/// from the observer end handler when #[WithSpan] is present.
static void callWithSpanHandlerPost(zend_execute_data *execute_data, zval *retval, zend_object *exception) {
    if (!OTEL_GL(requestScope_)->isFunctional()) {
        return;
    }

    bool scoped = OTEL_GL(config_)->get().scoped_deps_enabled;

    std::array<AutoZval, 4> params;
    getScopeNameOrThis(params[0].get(), execute_data);
    getCallArguments(params[1].get(), execute_data);
    getFunctionReturnValue(params[2].get(), retval);
    getCurrentException(params[3].get(), exception);

    constexpr std::string_view handlerPostUnscoped = "OpenTelemetry\\API\\Instrumentation\\WithSpanHandler::post"sv;
    auto handlerName = scoped ? PHP_SCOPER_PREFIX "OpenTelemetry\\API\\Instrumentation\\WithSpanHandler::post"sv : handlerPostUnscoped;

    AutoZval rv;
    try {
        // like for the post hooks, exit() ends the script (it cannot be honoured in the pre phase, where the VM does
        // not accept a pending exception)
        AutomaticExceptionStateRestorer restorer{PendingExit::keep};
        callMethod(nullptr, handlerName, params[0].get(), static_cast<int32_t>(params.size()), rv.get(), false);
        handleWithSpanHandlerException(execute_data, false);
    } catch (std::exception const &e) {
        ELOG_CRITICAL(OTEL_GL(logger_), INSTRUMENTATION, "callWithSpanHandlerPost exception: {}", e.what());
    }
}

void handleAndReleaseHookException(zend_object *exception) {
    if (!exception || isExceptionMarker(exception) || !instanceof_function(exception->ce, zend_ce_throwable)) {
        return;
    }

    ELOG_ERROR(OTEL_GL(logger_), INSTRUMENTATION, "Instrumentation hook error: {}", exceptionToString(exception));
    // it is the pending exception, do not leave EG(exception) pointing at an object that is about to be freed
    if (EG(exception) == exception) {
        EG(exception) = nullptr;
    }
    OBJ_RELEASE(exception);
}

uint32_t getFunctionArgumentIndex(zend_string *name, zend_function *function) {
	uint32_t numArgs = function->common.num_args;
#if PHP_VERSION_ID >= 80600
    // since PHP 8.6 arg_info is always zend_arg_info (names are zend_string), also for internal functions
    for (uint32_t i = 0; i < numArgs; i++) {
        if (zend_string_equals(name, function->common.arg_info[i].name)) {
            return i;
        }
    }
#else
	if (function->type == ZEND_USER_FUNCTION || (function->common.fn_flags & ZEND_ACC_USER_ARG_INFO)) {
		for (uint32_t i = 0; i < numArgs; i++) {
			if (zend_string_equals(name, function->op_array.arg_info[i].name)) {
				return i;
			}
		}
	} else {
        std::string_view nameSv(ZSTR_VAL(name), ZSTR_LEN(name));
		for (uint32_t i = 0; i < numArgs; i++) {
            std::string_view argName(function->internal_function.arg_info[i].name);
            if (nameSv == argName) {
                return i;
            }
		}
	}
#endif
    throw std::runtime_error("argument not found");
}

void argsPostProcessing(AutoZval &functionArgs, AutoZval &returnValue) {
    if (!returnValue.isArray()) {
        return;
    }
    if (zend_is_identical(returnValue.get(), functionArgs.get())) {
        return;
    }

    zend_ulong argIndex = 0;
    zend_string *argStrKey = nullptr;
    zval *argValue = nullptr;

    zend_execute_data *execute_data = EG(current_execute_data);
    zend_function *func = execute_data->func;
    const bool isInternal = func->type == ZEND_INTERNAL_FUNCTION;
    const uint32_t initialCallNumArgs = ZEND_CALL_NUM_ARGS(execute_data);
    // Arguments of an internal function are all stored right after the frame header. A user function has slots for
    // its declared parameters there, followed by compiled variables and temporaries, and only after those come the
    // arguments passed beyond the declared ones ("extra" arguments).
    const uint32_t declaredArgs = isInternal ? initialCallNumArgs : func->op_array.num_args;

    auto slotFor = [&](uint32_t index) -> zval * {
        if (isInternal || index < declaredArgs) {
            return ZEND_CALL_ARG(execute_data, index + 1);
        }
        return ZEND_CALL_VAR_NUM(execute_data, func->op_array.last_var + func->op_array.T) + (index - declaredArgs);
    };

    // does the parameter for the argument with this index have to be a reference (the variadic parameter counts for the rest)
    auto takesByReference = [&](uint32_t index) -> bool {
        zend_function const *fn = execute_data->func;
        if (index < fn->common.num_args) {
            return ZEND_ARG_SEND_MODE(&fn->common.arg_info[index]) == ZEND_SEND_BY_REF;
        }
        if (fn->common.fn_flags & ZEND_ACC_VARIADIC) {
            return ZEND_ARG_SEND_MODE(&fn->common.arg_info[fn->common.num_args]) == ZEND_SEND_BY_REF;
        }
        return false;
    };

    ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing declaredArgs: {} initialCallNumArgs: {}", declaredArgs, initialCallNumArgs);

    // The call gets as many arguments as the highest index in the returned array needs, for a named key it is the index of the
    // parameter (as in opentelemetry-php-instrumentation), a name of no parameter is ignored. Without any such key the call keeps the
    // arguments it had.
    bool hasIndex = false;
    zend_ulong highestArgIdx = 0;
    ZEND_HASH_FOREACH_KEY_VAL(Z_ARR_P(returnValue.get()), argIndex, argStrKey, argValue) {
        zend_ulong index = argIndex;
        if (argStrKey) {
            try {
                index = getFunctionArgumentIndex(argStrKey, func);
            } catch (std::exception const &) {
                continue;
            }
        }
        // a key that a call cannot hold (negative ones included) is not an argument, the others are still applied
        if (index >= std::numeric_limits<uint32_t>::max()) {
            // a hook that keeps returning it would fill the log: the first one is a warning, the next ones are for debugging
            static std::atomic<bool> warnedAboutKey = false;
            const bool alreadyWarned = warnedAboutKey.exchange(true, std::memory_order_relaxed);
            ELOG(OTEL_GL(logger_), alreadyWarned ? LogLevel::logLevel_debug : LogLevel::logLevel_warning, INSTRUMENTATION, "argsPostProcessing: ignoring the key {} of the arguments returned by the pre hook, it is not a valid argument index", static_cast<long>(index));
            continue;
        }
        hasIndex = true;
        highestArgIdx = std::max(highestArgIdx, index);
    } ZEND_HASH_FOREACH_END();

    uint32_t newCallNumArgs = hasIndex ? std::max(initialCallNumArgs, static_cast<uint32_t>(highestArgIdx) + 1) : initialCallNumArgs;
    bool mayHaveUndef = false;

    if (newCallNumArgs > initialCallNumArgs) {
        // Only arguments that do not fit into the already reserved slots need new room at the end of the frame.
        uint32_t reservedBefore = isInternal ? initialCallNumArgs : std::max(initialCallNumArgs, declaredArgs);
        uint32_t reservedAfter = isInternal ? newCallNumArgs : std::max(newCallNumArgs, declaredArgs);
        uint32_t slotsToAdd = reservedAfter - reservedBefore;

        ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing highestArgIdx: {} slotsToAdd: {} vm_stack free: {}", static_cast<unsigned long>(highestArgIdx), slotsToAdd, static_cast<size_t>(EG(vm_stack_end) - EG(vm_stack_top)));

        // Growing the frame, by moving the top of the VM stack, is only possible for a frame that lives on the current page
        // of the VM stack: it is then the call that is being executed, so nothing is allocated above it. A generator
        // resumes on a frame that lives on the heap. The top of the stack cannot be below the end of the frame. It can be above
        // it: a call with unpacked arguments, call_user_func_array() and named arguments grow the frame while the arguments
        // are sent, and what is left is a slack of this very frame that nothing else uses.
        zval *frameStart = reinterpret_cast<zval *>(execute_data);
        // see zend_vm_calc_used_stack(): the arguments, then common.T slots (for an internal function it is the slot where
        // the observer API keeps the previously observed frame), for a user function the variables, temporaries and extra arguments
        const zval *expectedFrameEnd = frameStart + ZEND_CALL_FRAME_SLOT
            + (isInternal ? initialCallNumArgs + func->common.T : func->op_array.last_var + func->op_array.T + (initialCallNumArgs > declaredArgs ? initialCallNumArgs - declaredArgs : 0));
        const bool frameOnCurrentStackPage = frameStart >= ZEND_VM_STACK_ELEMENTS(EG(vm_stack)) && frameStart < EG(vm_stack_end);
        const bool canGrowFrame = !(func->common.fn_flags & ZEND_ACC_GENERATOR) && frameOnCurrentStackPage && EG(vm_stack_top) >= expectedFrameEnd;

        const zval *newFrameEnd = expectedFrameEnd + slotsToAdd;
        if (slotsToAdd > 0 && (!canGrowFrame || newFrameEnd >= EG(vm_stack_end))) {
            // The frame is the last one on the stack; growing it past the end of the page would mean moving it.
            // Arguments that need no new slot (replaced ones, skipped declared parameters) are still applied.
            // a generator comes here on every resume, and a hot function on every call: a warning only the first time
            static std::atomic<bool> warnedAboutRoom = false;
            const bool isGenerator = (func->common.fn_flags & ZEND_ACC_GENERATOR) != 0;
            const bool quiet = isGenerator || warnedAboutRoom.exchange(true, std::memory_order_relaxed);
            ELOG(OTEL_GL(logger_), quiet ? LogLevel::logLevel_debug : LogLevel::logLevel_warning, INSTRUMENTATION, "argsPostProcessing: cannot add {} arguments to the frame (not enough room left in the stack page or the frame cannot grow), ignoring arguments beyond the existing slots", slotsToAdd);
            newCallNumArgs = isInternal ? initialCallNumArgs : std::max(initialCallNumArgs, std::min(newCallNumArgs, declaredArgs));
            slotsToAdd = 0;
        }
        if (slotsToAdd > 0 && EG(vm_stack_top) < newFrameEnd) {
            EG(vm_stack_top) = const_cast<zval *>(newFrameEnd);
        }

        if (isInternal && slotsToAdd > 0 && func->common.T > 0) {
            // The observer API keeps the previously observed frame in the last of the common.T slots after the arguments, and
            // reads it from there when the call ends, counting from the number of arguments the call has by then. Move it
            // to where it will be looked for, the new arguments are going to be written over the old place.
            zval *oldSlot = ZEND_CALL_VAR_NUM(execute_data, initialCallNumArgs + func->common.T - 1);
            zval *newSlot = ZEND_CALL_VAR_NUM(execute_data, newCallNumArgs + func->common.T - 1);
            ZVAL_COPY_VALUE(newSlot, oldSlot);
        }

        // undefine all new slots, those not assigned below stay undefined and get their defaults afterwards
        for (uint32_t idx = initialCallNumArgs; idx < newCallNumArgs; ++idx) {
            ZVAL_UNDEF(slotFor(idx));
        }
        ZEND_CALL_NUM_ARGS(execute_data) = newCallNumArgs;
        ZEND_ADD_CALL_FLAG(execute_data, ZEND_CALL_MAY_HAVE_UNDEF);
        mayHaveUndef = true;

    }

    // The flag makes the engine release the extra arguments on return, and it assumes there is at least one. The engine
    // sets it only if some of the extra arguments the call came with is refcounted, a hook can replace them with others.
    if (!isInternal && ZEND_CALL_NUM_ARGS(execute_data) > declaredArgs) {
        ZEND_ADD_CALL_FLAG(execute_data, ZEND_CALL_FREE_EXTRA_ARGS);
    }

    ZEND_HASH_FOREACH_KEY_VAL(Z_ARR_P(returnValue.get()), argIndex, argStrKey, argValue) {
        if (argStrKey) {
            ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing str: {}", ZSTR_VAL(argStrKey));

            try {
                argIndex = getFunctionArgumentIndex(argStrKey, execute_data->func);
            } catch (std::exception const &e) {
                ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "postProcessing argument index not found for: '{}'", ZSTR_VAL(argStrKey));
                continue;
            }
        }
        ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing idx: {}", static_cast<unsigned long>(argIndex));

        if (argIndex >= newCallNumArgs) {
            // There was no room for it, or it is a named argument of a parameter the call did not pass: the function would
            // overwrite the slot with the default value and the value of the hook would be lost (and leaked).
            continue;
        }
        zval *target = slotFor(argIndex);
        zval value;
        // a reference left in the array by the hook (foreach by reference) must not end up inside a reference or a slot
        ZVAL_COPY_DEREF(&value, argValue);

        if (argIndex < initialCallNumArgs && Z_ISREF_P(target)) {
            // An argument passed by reference: its slot holds the reference that the variable of the caller shares. Replacing the
            // slot with the value would break that link (the caller does not see what the function writes, and an internal function
            // that writes to the argument fails), so the value is assigned through the reference.
            zend_reference *ref = Z_REF_P(target);
            if (ZEND_REF_HAS_TYPE_SOURCES(ref)) {
                // a typed property or variable is behind it, it would have to be checked against the type
                ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing: not replacing the argument {}, it is a reference to a typed property", static_cast<unsigned long>(argIndex));
                zval_ptr_dtor(&value);
                continue;
            }
            // as zend_assign_to_variable() does: the new value is in place when the destructor of the old one runs
            zval previous;
            ZVAL_COPY_VALUE(&previous, &ref->val);
            ZVAL_COPY_VALUE(&ref->val, &value);
            zval_ptr_dtor(&previous);
            continue;
        }

        zval previousValue;
        ZVAL_COPY_VALUE(&previousValue, target);
        if (argIndex >= initialCallNumArgs && takesByReference(argIndex)) {
            // an argument the caller did not pass, for a parameter that has to be a reference
            ZVAL_NEW_REF(target, &value);
        } else {
            ZVAL_COPY_VALUE(target, &value);
        }
        zval_ptr_dtor(&previousValue);
    } ZEND_HASH_FOREACH_END();

    if (mayHaveUndef) {
        // Parameters that were skipped over get their default values (or null if there is none). The engine looks at
        // the first ZEND_CALL_NUM_ARGS arguments as if they were declared parameters, so for a user function only
        // the declared ones may be counted: the rest are extra arguments, stored elsewhere.
        const uint32_t numArgs = ZEND_CALL_NUM_ARGS(execute_data);
        // For an internal function the engine looks up the default in the argument info (the variadic parameter comes
        // last), there is none for a slot past it.
        const uint32_t handledArgs = std::min(numArgs, isInternal ? func->common.num_args + ((func->common.fn_flags & ZEND_ACC_VARIADIC) ? 1 : 0) : declaredArgs);
        ZEND_CALL_NUM_ARGS(execute_data) = handledArgs;
        // The engine does this before the callee frame becomes the current one, so an exception from evaluating a
        // default is raised in the caller. Do the same, and put the caller's state back afterwards.
        zend_execute_data *currentFrame = EG(current_execute_data);
        zend_execute_data *callerFrame = currentFrame->prev_execute_data;
        // Without a caller (a shutdown function, a destructor at shutdown: called from C) the fake frame of the engine would
        // be its own predecessor and building an exception would walk it for ever, so the engine is not asked to evaluate the
        // defaults. A literal default needs no evaluation: it is copied from the RECV_INIT of the parameter, as the engine would.
        // What is left (a constant expression, a parameter without a default) becomes null below.
        bool failed = true;
        if (!callerFrame && !isInternal) {
            for (uint32_t idx = 0; idx < handledArgs; ++idx) {
                zval *arg = slotFor(idx);
                if (!Z_ISUNDEF_P(arg)) {
                    continue;
                }
                const zend_op *recv = &func->op_array.opcodes[idx];
                if (recv->opcode != ZEND_RECV_INIT) {
                    continue;
                }
                zval *defaultValue = RT_CONSTANT(recv, recv->op2);
                if (Z_TYPE_P(defaultValue) != IS_CONSTANT_AST) {
                    ZVAL_COPY(arg, defaultValue);
                }
            }
        }
        if (callerFrame) {
            const zend_op *callerOpline = callerFrame->opline;
            const zend_op *opLineBeforeException = EG(opline_before_exception);
            // evaluating a default runs the function on a fake frame, which moves its opline and unlinks it from its caller
            const zend_op *calleeOpline = execute_data->opline;
            zend_execute_data *calleePrevious = execute_data->prev_execute_data;
            const int exitStatus = EG(exit_status);
            EG(current_execute_data) = callerFrame;
            failed = zend_handle_undef_args(execute_data) == FAILURE;
            EG(current_execute_data) = currentFrame;
            execute_data->opline = calleeOpline;
            execute_data->prev_execute_data = calleePrevious;

            // Evaluating a default can throw (constant that does not exist, class that cannot be loaded) or call exit().
            // Neither may reach the observed function, the hook already ran.
            if (EG(exception)) {
                zend_object *thrown = EG(exception);
                if (zend_is_unwind_exit(thrown)) {
                    EG(exit_status) = exitStatus; // exit(code) is dropped, the script goes on
                    ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing: exit() while evaluating the default of a skipped parameter was dropped");
                } else {
                    ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "argsPostProcessing: evaluating the default of a skipped parameter failed: {}", exceptionToString(thrown));
                }
                EG(exception) = nullptr;
                OBJ_RELEASE(thrown);
                releaseAndClearPrevException();
                failed = true;
            }
            callerFrame->opline = callerOpline;
            EG(opline_before_exception) = opLineBeforeException;
        }
        ZEND_CALL_NUM_ARGS(execute_data) = numArgs;

        // Slots that are still undefined: all of them if the defaults could not be applied (the engine stops at the first
        // that fails, so those after it do not get theirs either), otherwise the gaps past the parameters, which have no default.
        for (uint32_t idx = failed ? 0 : handledArgs; idx < numArgs; ++idx) {
            zval *arg = slotFor(idx);
            if (Z_ISUNDEF_P(arg)) {
                if (takesByReference(idx)) {
                    zval null{};
                    ZVAL_NULL(&null);
                    ZVAL_NEW_REF(arg, &null);
                } else {
                    ZVAL_NULL(arg);
                }
            }
        }
    }
}

void callPreHook(AutoZval &prehook) {
    zend_fcall_info fci = empty_fcall_info;
    zend_fcall_info_cache fcc = empty_fcall_info_cache;

    if (zend_fcall_info_init(const_cast<zval *>(prehook.get()), 0, &fci, &fcc, nullptr, nullptr) == FAILURE) {
        throw std::runtime_error("Unable to initialize prehook fcall");
    }

    std::array<AutoZval, 6> parameters;
    getScopeNameOrThis(parameters[0].get(), EG(current_execute_data));
    getCallArguments(parameters[1].get(), EG(current_execute_data));
    getFunctionDeclaringScope(parameters[2].get(), EG(current_execute_data));
    getFunctionName(parameters[3].get(), EG(current_execute_data));
    getFunctionDeclarationFileName(parameters[4].get(), EG(current_execute_data));
    getFunctionDeclarationLineNo(parameters[5].get(), EG(current_execute_data));

    AutoZval ret;
    fci.param_count = parameters.size();
    fci.params = parameters[0].get();
    fci.named_params = nullptr;
    fci.retval = ret.get();
    if (zend_call_function(&fci, &fcc) != SUCCESS) {
        throw std::runtime_error("Unable to call prehook function");
    }

    argsPostProcessing(parameters[1], ret);
}

void callPostHook(AutoZval &hook, zval *return_value, zend_object *exception, zend_execute_data *execute_data) {
    zend_fcall_info fci = empty_fcall_info;
    zend_fcall_info_cache fcc = empty_fcall_info_cache;

    if (zend_fcall_info_init(const_cast<zval *>(hook.get()), 0, &fci, &fcc, nullptr, nullptr) == FAILURE) {
        throw std::runtime_error("Unable to initialize posthook fcall");
    }

    std::array<AutoZval, 8> parameters;
    getScopeNameOrThis(parameters[0].get(), EG(current_execute_data));
    getCallArguments(parameters[1].get(), EG(current_execute_data));
    getFunctionReturnValue(parameters[2].get(), return_value);
    getCurrentException(parameters[3].get(), exception);
    getFunctionDeclaringScope(parameters[4].get(), EG(current_execute_data));
    getFunctionName(parameters[5].get(), EG(current_execute_data));
    getFunctionDeclarationFileName(parameters[6].get(), EG(current_execute_data));
    getFunctionDeclarationLineNo(parameters[7].get(), EG(current_execute_data));

    AutoZval hookRv;
    fci.param_count = parameters.size();
    fci.params = parameters[0].get();
    fci.named_params = nullptr;
    fci.retval = hookRv.get();

    if (zend_call_function(&fci, &fcc) != SUCCESS) {
        throw std::runtime_error("Unable to call posthook function");
    }

    if (Z_TYPE_P(hookRv.get()) == IS_UNDEF) {
        return;
    }

    if (!return_value) {
        return;
    }

    // thre is no way to distinguish if posthook returned NULL, becuase in PHP functions are always returning NULL, even if there is no return keyword
    // in that case we can only try to overwrite return value for posthooks with return value type specified explicitly
    if (!(fcc.function_handler->op_array.fn_flags & ZEND_ACC_HAS_RETURN_TYPE) || (ZEND_TYPE_PURE_MASK(fcc.function_handler->common.arg_info[-1].type) & MAY_BE_VOID)) {
        ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "callPostHook hook doesn't explicitly specify return type other than void");
        return;
    }

    if (execute_data->func->common.fn_flags & ZEND_ACC_HAS_RETURN_TYPE) {
        // uncomment if want to block possibility of adding rv to instrumented void-rv function
        // if ((ZEND_TYPE_PURE_MASK(execute_data->func->common.arg_info[-1].type) & MAY_BE_VOID)) {
        //     return;
        // }
        bool sameType = ZEND_TYPE_CONTAINS_CODE(execute_data->func->common.arg_info[-1].type, Z_TYPE_P(hookRv.get()));
        ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "callPostHook hasRvType: {}, isVoid: {:d} sameType: {:d}, hookRvType: {}", execute_data->func->common.fn_flags & ZEND_ACC_HAS_RETURN_TYPE, static_cast<bool>(ZEND_TYPE_PURE_MASK(execute_data->func->common.arg_info[-1].type) & MAY_BE_VOID), sameType, hookRv.getType());
    }

    zval_ptr_dtor(return_value);
    ZVAL_COPY(return_value, hookRv.get());
}

void observerFcallBeginHandler(zend_execute_data *execute_data);
void observerFcallEndHandler(zend_execute_data *execute_data, zval *retval);

static InstrumentedFunctionHooksStorage_t &hooksStorage() {
    return *reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get());
}

#if PHP_VERSION_ID < 80400
// before PHP 8.4 the macro is private to zend_observer.c, and a function of any kind uses one slot
#define OTEL_OBSERVER_DATA(function) (reinterpret_cast<zend_observer_fcall_begin_handler *>(&ZEND_OP_ARRAY_EXTENSION((&(function)->common), zend_observer_fcall_op_array_extension)))
#else
#define OTEL_OBSERVER_DATA(function) ZEND_OBSERVER_DATA(function)
#endif

/// Which of the observer handlers a function needs, given the callbacks stored for it. pairHandlers requires both whenever one is needed.
static ObservedHandlers requiredHandlers(std::list<InstrumentedFunctionHooksStorage_t::callbacks_t> const *callbacks, bool haveAttrHook, bool pairHandlers) {
    ObservedHandlers required{haveAttrHook, haveAttrHook};
    if (callbacks) {
        for (auto const &item : *callbacks) {
            required.begin = required.begin || !item.first.isNull();
            required.end = required.end || !item.second.isNull();
        }
    }
    // The begin handler sends the enter notification and the end handler the exit one, so with inferred spans both are registered together.
    // Otherwise a hook added later to an already observed function would unbalance them.
    // This applies to every function that has any hook (pre-only, post-only, #[WithSpan], debug_instrument_all). With debug_instrument_all
    // every user function is notified, so each return ends the inferred spans started inside it and inferred spans come out fragmented.
    // That combination is a debugging aid and is not supported together with inferred spans.
    if ((required.begin || required.end) && OTEL_GL(config_)->get().inferred_spans_enabled) {
        required = {true, true};
    }
    // The hooks of internal functions are skipped while the request is not functional. The begin handler decides that when the call starts
    // and the end handler consumes the decision, so one of them cannot work without the other.
    if ((required.begin || required.end) && pairHandlers) {
        required = {true, true};
    }
    return required;
}

/// The observer slot of a function, the same for a function and its copies that share the run-time cache. Null if the
/// run-time cache of the function does not exist yet, which means that the function has not been called in this request.
static void const *observerSlot(zend_function *func) {
    if (ZEND_MAP_PTR_GET(func->common.run_time_cache) == nullptr) {
        return nullptr;
    }
    return OTEL_OBSERVER_DATA(func);
}

/// The hash the observer handlers compute for a call of the function, see getClassAndFunctionHashFromExecuteData().
static zend_ulong hashOfFunction(zend_function const *func) {
    std::string_view className;
    if (func->common.scope && func->common.scope->name) {
        className = {ZSTR_VAL(func->common.scope->name), ZSTR_LEN(func->common.scope->name)};
    }
    std::string_view functionName;
    if (func->common.function_name) {
        functionName = {ZSTR_VAL(func->common.function_name), ZSTR_LEN(func->common.function_name)};
    }
    return hashClassAndFunctionNameLowercase(className, functionName);
}

void registerObserver() {
    zend_observer_fcall_register(registerObserverHandlers);
    observerRegistered.store(true, std::memory_order_relaxed);
}

/// The observer API decides about a function once per request, on its first call, by asking registerObserverHandlers().
/// A function that has already been called in this request, before its hook was added by hook(), stays unobserved until the
/// next request, so the handlers are added to it here. Does nothing when the function has not been called yet, then
/// registerObserverHandlers() will see the hook.
static void ensureObserved(LoggerInterface *log, zend_function *func, zend_ulong hash) {
    // ZEND_OBSERVER_ENABLED is true when any extension is an observer. If this one is not (the distro is disabled),
    // the handlers in the slot belong to other observers and adding ours would change what they do.
    if (!observerRegistered.load(std::memory_order_relaxed) || !ZEND_OBSERVER_ENABLED) {
        return;
    }
    void const *slot = observerSlot(func);
    if (slot == nullptr || *static_cast<zend_observer_fcall_begin_handler const *>(slot) == nullptr) {
        return;
    }

    auto &installStorage = hooksStorage();
    if (installStorage.isBeingInstalled(slot)) {
        // Zend is initializing this slot, the initializer (registerObserverHandlers) looks the hooks up again when it has finished
        // evaluating the attributes, which is the only place where it runs PHP code, so this hook is not lost.
        ELOG_DEBUG(log, INSTRUMENTATION, "ensureObserved 0x{:X} the observer slot is being initialized, observer handlers are not added", hash);
        return;
    }

    // The handlers look the callbacks up by the class that declares the function. A hook for a subclass that only inherits
    // the method is stored under another hash and is never found by them, the same as for a function that has not been called.
    if (hashOfFunction(func) != hash) {
        ELOG_DEBUG(log, INSTRUMENTATION, "ensureObserved 0x{:X} the function is declared by another class than the one of the hook, observer handlers are not added", hash);
        return;
    }

    auto &storage = hooksStorage();
    const ObservedHandlers have = storage.observedFunction(slot);
    ObservedHandlers required = requiredHandlers(storage.find(hash), false, func->type == ZEND_INTERNAL_FUNCTION);
    // Without any handler of ours in the slot, the calls that are already running will reach our end handler (if another observer had an
    // end handler, Zend linked them when they started, and the end handlers are read when they return) without ever having run the pre hooks.
    // Both handlers are added then and the end handler skips the calls whose begin handler has not run, see begunFrames.
    // When our end handler is already there (a post-only hook), those calls already reach it and their post hooks must keep running.
    // The price is that a post hook of a hook added now also runs for them, without its pre hook: the callbacks of a function are not
    // told apart by the time they were registered.
    const bool late = !have.begin && !have.end && (required.begin || required.end);
    if (late) {
        required = {true, true};
    }
    const bool addBegin = required.begin && !have.begin;
    const bool addEnd = required.end && !have.end;
    if (!addBegin && !addEnd) {
        return;
    }

    // Known limitation: zend_observer_add_end_handler() puts the new handler in front of the others and moves them one place on. If this
    // runs from an end handler of another observer of the same function (that handler calls hook() for the function it observes), Zend's
    // loop over the end handlers reaches the moved handler again and runs it twice. There is no way to tell this apart from a call made
    // from the body of the function, which is safe, so it is not handled.
    // The begin handlers of a call that is already running have already run, so the begin handler added here is used from the next call.
    // The end handlers are read when a call returns: the end handler added here is reached by the running calls that Zend linked when they
    // began (because some observer had an end handler then). begunFrames filters those out when there was no handler of ours before.
    if (addBegin) {
        zend_observer_add_begin_handler(func, observerFcallBeginHandler);
    }
    if (addEnd) {
        zend_observer_add_end_handler(func, observerFcallEndHandler);
    }
    storage.setObservedFunction(slot, {have.begin || addBegin, have.end || addEnd});
    if (late) {
        storage.markLate(slot);
    }
    ELOG_DEBUG(log, INSTRUMENTATION, "ensureObserved 0x{:X} added observer handlers to an already called function, begin: {:d} end: {:d}", hash, addBegin, addEnd);
}

bool instrumentFunction(LoggerInterface *log, std::string_view cName, std::string_view fName, zval *callableOnEntry, zval *callableOnExit) {
    //TODO use hash struct instead of combined to prevent collisions

    // hook('\\Some\\Class', '\\Some\\func') is the same function as hook('Some\\Class', 'Some\\func')
    if (!cName.empty() && cName.front() == '\\') {
        cName.remove_prefix(1);
    }
    if (!fName.empty() && fName.front() == '\\') {
        fName.remove_prefix(1);
    }

    std::string className{cName.data(), cName.length()};
    std::string functionName{fName.data(), fName.length()};

    std::transform(className.begin(), className.end(), className.begin(), [](unsigned char c){ return std::tolower(c); });
    std::transform(functionName.begin(), functionName.end(), functionName.begin(), [](unsigned char c){ return std::tolower(c); });

    zend_ulong hash = hashClassAndFunctionNameLowercase(className, functionName);

    reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->store(hash, AutoZval{callableOnEntry}, AutoZval{callableOnExit});

    ELOG_DEBUG(log, INSTRUMENTATION, "instrumentFunction 0x{:X} {}::{} hook stored", hash, className, functionName);

    // Functions are instrumented by the observer API, which decides about a function on its first call within a request
    // (see registerObserverHandlers). Only a function that has already been called in this request needs to be handled here.
    // This requires the function to already be resolvable.
    HashTable *table = nullptr;
    if (className.empty()) {
        table = EG(function_table);
    } else if (EG(class_table)) {
        auto ce = static_cast<zend_class_entry *>(zend_hash_str_find_ptr(EG(class_table), className.data(), className.length()));
        if (ce) {
            table = &ce->function_table;
        }
    }

    zend_function *func = table ? reinterpret_cast<zend_function *>(zend_hash_str_find_ptr(table, functionName.data(), functionName.length())) : nullptr;
    if (!func) {
        ELOG_DEBUG(log, INSTRUMENTATION, "instrumentFunction {}::{} not resolvable yet - hook left for lazy zend_observer resolution.", className, functionName);
    } else {
        ensureObserved(log, func, hash);
        ELOG_DEBUG(log, INSTRUMENTATION, "instrumentFunction {}::{} {} function, key: 0x{:X}", className, functionName, ZEND_USER_CODE(func->common.type) ? "user-space" : "internal", hash);
    }

    return true;
}



// The hooks of internal functions have always been skipped while the request is not functional (during the bootstrap, or after it failed),
// the instrumentations are not ready to be called by then.
// The decision is made when the call starts and remembered for its end handler, which may run when the request is in another state.
static bool skipHooksOfInternalFunction(zend_execute_data *execute_data) {
    if (execute_data->func->type != ZEND_INTERNAL_FUNCTION || OTEL_GL(requestScope_)->isFunctional()) {
        return false;
    }
    hooksStorage().endHandlerSkipped.add(execute_data);
    return true;
}

/// Adds the call to the calls whose end handler is running, removes it when the end handler returns. A call that is interrupted
/// by a fatal error stays there until Zend runs its end handler again at shutdown, which removes it.
class EndHandlerRunningGuard {
public:
    EndHandlerRunningGuard(CallFrameSet &set, zend_execute_data *execute_data) : set_(set), executeData_(execute_data) {
        set_.add(executeData_);
    }

    ~EndHandlerRunningGuard() {
        set_.remove(executeData_);
    }

    EndHandlerRunningGuard(EndHandlerRunningGuard const &) = delete;
    EndHandlerRunningGuard &operator=(EndHandlerRunningGuard const &) = delete;

private:
    CallFrameSet &set_;
    zend_execute_data *executeData_;
};

void observerFcallBeginHandler(zend_execute_data *execute_data) {
    if (skipHooksOfInternalFunction(execute_data)) {
        return;
    }
    {
        auto &storage = hooksStorage();
        if (void const *slot = observerSlot(execute_data->func); slot && storage.isLate(slot)) {
            storage.begunFrames.add(execute_data);
        }
    }

    auto hash = getClassAndFunctionHashFromExecuteData(execute_data);
    ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "observerFcallBeginHandler hash 0x{:X}", hash);

    // Both observer handlers are registered together for every hooked function when inferred spans are enabled (see registerObserverHandlers),
    // so the enter sent here always has the matching exit sent by observerFcallEndHandler, whatever hooks are added later.
    notifyInferredSpansHookedFunction(false);

    auto callbacks = reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->find(hash);
    auto attrMeta = AttrHooksStorage::getInstance().find(execute_data->func);

    if (callbacks) {
        for (auto &callback : *callbacks) {
            if (callback.first.isNull() || callback.first.isUndef()) {
                continue;
            }
            try {
                AutomaticExceptionStateRestorer restorer;
                callPreHook(callback.first);
                handleAndReleaseHookException(EG(exception));
            } catch (std::exception const &e) {
                auto [cls, func] = getClassAndFunctionName(execute_data);
                ELOG_CRITICAL(OTEL_GL(logger_), INSTRUMENTATION, "observerFcallBeginHandler. Unable to call prehook for 0x{:X} {}::{}: '{}'", hash, cls, func, e.what());
            }
        }
    }

    // Attribute-based WithSpan hook
    if (attrMeta) {
        callWithSpanHandlerPre(execute_data, *attrMeta);
    } else if (!callbacks) {
        auto [cls, func] = getClassAndFunctionName(execute_data);
        ELOG_ERROR(OTEL_GL(logger_), INSTRUMENTATION, "Unable to find prehook handler for 0x{:X} {}::{}", hash, cls, func);
    }
}

void observerFcallEndHandler(zend_execute_data *execute_data, zval *retval) {
    auto &storage = hooksStorage();
    // A frame in endHandlerRunning is one whose end handler was interrupted by a fatal error: Zend runs the end handlers of the calls it
    // still considers open once more at shutdown (zend_observer_fcall_end_all), this is the only way in. The entry is removed here,
    // nothing else would do it, and a later call that gets the same address must not be taken for this one.
    if (storage.endHandlerSkipped.remove(execute_data) || storage.endHandlerRunning.remove(execute_data)) {
        return;
    }
    if (void const *slot = observerSlot(execute_data->func); slot && storage.isLate(slot) && !storage.begunFrames.remove(execute_data)) {
        return;
    }
    EndHandlerRunningGuard endRunning{storage.endHandlerRunning, execute_data};

    auto hash = getClassAndFunctionHashFromExecuteData(execute_data);
    ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "observerFcallEndHandler hash 0x{:X}", hash);

    auto samplingSuspension = notifyInferredSpansHookedFunction(true);

    auto callbacks = reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->find(hash);
    // Attribute-based WithSpan hook. Its pre ran after the pre hooks, so its post runs before their posts (LIFO).
    const bool hasAttrMeta = AttrHooksStorage::getInstance().contains(execute_data->func);
    if (hasAttrMeta) {
        AutomaticExceptionStateRestorer restorer{PendingExit::keep};
        callWithSpanHandlerPost(execute_data, retval, restorer.getException());
    }

    if (callbacks) {
        // post hooks run in reverse order of registration (LIFO), so that hooks wrapping the same function nest properly
        for (auto it = callbacks->rbegin(); it != callbacks->rend(); ++it) {
            auto &callback = *it;
            if (callback.second.isNull() || callback.second.isUndef()) {
                continue;
            }
            try {
                AutomaticExceptionStateRestorer restorer{PendingExit::keep};
                callPostHook(callback.second, retval, restorer.getException(), execute_data);
                handleAndReleaseHookException(EG(exception));
            } catch (std::exception const &e) {
                auto [cls, func] = getClassAndFunctionName(execute_data);
                ELOG_CRITICAL(OTEL_GL(logger_), INSTRUMENTATION, "observerFcallEndHandler. Unable to call posthook for 0x{:X} {}::{}: '{}'", hash, cls, func, e.what());
            }
        }
    }

    if (!hasAttrMeta && !callbacks) {
        auto [cls, func] = getClassAndFunctionName(execute_data);
        ELOG_ERROR(OTEL_GL(logger_), INSTRUMENTATION, "Unable to find posthook handler for 0x{:X} {}::{}", hash, cls, func);
    }
}

/// Marks the slot of a function as being initialized for the time of registerObserverHandlers(), see ensureObserved().
class SlotInstallGuard {
public:
    explicit SlotInstallGuard(void const *slot) : slot_(slot) {
        if (slot_) {
            hooksStorage().beginInstall(slot_);
        }
    }

    ~SlotInstallGuard() {
        if (slot_) {
            hooksStorage().endInstall(slot_);
        }
    }

    SlotInstallGuard(SlotInstallGuard const &) = delete;
    SlotInstallGuard &operator=(SlotInstallGuard const &) = delete;

private:
    void const *slot_;
};

zend_observer_fcall_handlers registerObserverHandlers(zend_execute_data *execute_data) {
    // the address of a freed function can be reused, make sure that nothing of its predecessor is left
    void const *slot = observerSlot(execute_data->func);
    if (slot) {
        hooksStorage().forgetObservedFunction(slot);
    }
    SlotInstallGuard installing{slot};

    auto hash = getClassAndFunctionHashFromExecuteData(execute_data);
    if (hash == 0) {
        ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "registerObserverHandlers main scope");
        return {nullptr, nullptr};
    }

    auto findCallbacks = [&]() {
        auto callbacks = reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->find(hash);
        if (!callbacks) {
            if (OTEL_GL(logger_)->doesMeetsLevelCondition(LogLevel::logLevel_trace)) {
                auto [cls, func] = getClassAndFunctionName(execute_data);
                ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "registerObserverHandlers hash: 0x{:X} {}::{}, not marked to be instrumented", hash, cls, func);
            }

            // lookup for class interfaces
            auto ce = execute_data->func->common.scope;
            if (ce) {
                for (uint32_t i = 0; i < ce->num_interfaces; ++i) {
                    std::string_view ifaceName{ZSTR_VAL(ce->interfaces[i]->name), ZSTR_LEN(ce->interfaces[i]->name)};
                    std::string_view funcName{ZSTR_VAL(execute_data->func->common.function_name), ZSTR_LEN(execute_data->func->common.function_name)};
                    zend_ulong ifaceHash = hashClassAndFunctionNameLowercase(ifaceName, funcName);

                    callbacks = reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->find(ifaceHash);
                    if (callbacks) {
                        if (OTEL_GL(logger_)->doesMeetsLevelCondition(LogLevel::logLevel_trace)) {
                            auto [cls, func] = getClassAndFunctionName(execute_data);
                            ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "registerObserverHandlers hash: 0x{:X} {}::{}, will be instrumented because interface 0x{:X} '{}' was marked to be instrumented", hash, cls, func, ifaceHash, ifaceName);
                        }
                        // copy callbacks from interface storage hash to implementation hash
                        for (auto &item : *callbacks) {
                            reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->store(hash, AutoZval(item.first.get()), AutoZval(item.second.get()));
                        }
                        break;
                    }
                }
            }
        }
        return callbacks;
    };

    auto callbacks = findCallbacks();

    const bool isUserFunction = ZEND_USER_CODE(execute_data->func->common.type);

    if (isUserFunction && OTEL_GL(config_)->get().debug_instrument_all && OTEL_GL(requestScope_)->isFunctional()) {
        std::string_view filename(ZSTR_VAL(execute_data->func->op_array.filename), ZSTR_LEN(execute_data->func->op_array.filename));
        if (!(execute_data->func->common.fn_flags & ZEND_ACC_CLOSURE) && filename.find("/opentelemetry/php/distro/") == std::string_view::npos && filename.find("/open-telemetry/") == std::string_view::npos) {
            auto preHookName = OTEL_GL(config_)->get().scoped_deps_enabled ? PHP_SCOPER_PREFIX "OpenTelemetry\\Distro\\PhpPartFacade::debugPreHook"sv : "OpenTelemetry\\Distro\\PhpPartFacade::debugPreHook"sv;
            auto postHookName = OTEL_GL(config_)->get().scoped_deps_enabled ? PHP_SCOPER_PREFIX "OpenTelemetry\\Distro\\PhpPartFacade::debugPostHook"sv : "OpenTelemetry\\Distro\\PhpPartFacade::debugPostHook"sv;
            callbacks = reinterpret_cast<InstrumentedFunctionHooksStorage_t *>(OTEL_GL(hooksStorage_).get())->storeFront(hash, AutoZval(preHookName), AutoZval(postHookName));
        }
    }

    // Attribute-based hooks: register if attr_hooks_enabled and #[WithSpan] is present (not applicable to internal functions).
    // Works independently of user hooks registered via hook().
    bool haveAttrHook = false;
    bool attributeEvaluated = false;
    if (isUserFunction) {
        auto *func = execute_data->func;
        // the address of a freed function can be reused, make sure that nothing of its predecessor is left
        AttrHooksStorage::getInstance().erase(func);
    }
    if (isUserFunction && OTEL_GL(config_)->get().attr_hooks_enabled) {
        auto *func = execute_data->func;
        if (hasWithSpanAttribute(func)) {
            attributeEvaluated = true;
            AttributeArgEvaluator evaluator;
            auto metaOpt = readWithSpanMetadata(func, evaluator);
            if (metaOpt) {
                reportAttributeEvaluationFailure(evaluator, execute_data, *metaOpt, false);
                AttrHooksStorage::getInstance().store(func, std::move(*metaOpt));
                haveAttrHook = true;
                ELOG_DEBUG(OTEL_GL(logger_), INSTRUMENTATION, "registerObserverHandlers hash: 0x{:X} registered attribute hook (#[WithSpan])", hash);
            }
        }
    }

    // The attribute arguments are evaluated as PHP code, which can run an autoloader that calls hook() for this function. Its hook is
    // not found by the lookup above if it is the first one for the function, and ensureObserved() ignores the slot during this call.
    if (attributeEvaluated && !callbacks) {
        callbacks = findCallbacks();
    }

    if (!callbacks && !haveAttrHook) {
        return {nullptr, nullptr};
    }

    const ObservedHandlers required = requiredHandlers(callbacks, haveAttrHook, !isUserFunction);
    ELOG_TRACE(OTEL_GL(logger_), INSTRUMENTATION, "registerObserverHandlers hash: 0x{:X}, havePreHooks: {:d} havePostHooks: {:d} haveAttrHook: {:d}", hash, required.begin, required.end, haveAttrHook);

    if (slot) {
        hooksStorage().setObservedFunction(slot, required);
    }
    return {required.begin ? observerFcallBeginHandler : nullptr, required.end ? observerFcallEndHandler : nullptr};
}



}

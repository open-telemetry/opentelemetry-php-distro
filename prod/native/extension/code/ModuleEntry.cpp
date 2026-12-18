#ifdef HAVE_CONFIG_H
# include "config.h"
#endif
#include "otel_distro_version.h"

#include "ModuleGlobals.h"
// external libraries
#include <main/php.h>
#include <Zend/zend_types.h>

#include "ModuleInit.h"

#include "AutoZval.h"
#include "config/OptionValueProvider.h"
#include "coordinator/CoordinatorSharedDataQueue.h"
#include "coordinator/CoordinatorProcess.h"
#include "CommonUtils.h"
#include "os/OsUtils.h"
#include "InferredSpans.h"
#include "InternalFunctionInstrumentation.h"
#include "Logger.h"
#include "ModuleInfo.h"
#include "ModuleFunctions.h"
#include "PhpBridge.h"
#include "PhpBridgeInterface.h"
#include "ProcessState.h"
#include "Hooking.h"
#include "RequestScope.h"
#include "ResourceDetector.h"
#include "SigSegvHandler.h"
#include "VendorCustomizationsInterface.h"

ZEND_DECLARE_MODULE_GLOBALS( opentelemetry_distro )

#ifndef ZEND_PARSE_PARAMETERS_NONE
#   define ZEND_PARSE_PARAMETERS_NONE() \
        ZEND_PARSE_PARAMETERS_START(0, 0) \
        ZEND_PARSE_PARAMETERS_END()
#endif

PHP_RINIT_FUNCTION(opentelemetry_distro) {
    opentelemetry::php::threadStartup();

    if (OTEL_G(globals)->threadActive_) {
        opentelemetry::php::ProcessState::setSdkEnvironment();
    }

    OTEL_G(globals)->requestScope_->onRequestInit();

    // Install inferred spans hooks if enabled (handles remote config enabling after MINIT)
    if (OTEL_G(globals)->threadActive_ && OTEL_G(globals)->config_->get().inferred_spans_enabled) {
        opentelemetry::php::Hooking::getInstance().enableInferredSpansHooks();
    }

    return SUCCESS;
}

PHP_RSHUTDOWN_FUNCTION(opentelemetry_distro) {
    OTEL_G(globals)->requestScope_->onRequestShutdown();
    return SUCCESS;
}

zend_result  opentelemetry_distro_request_postdeactivate(void) {
    OTEL_G(globals)->requestScope_->onRequestPostDeactivate();
    return SUCCESS;
}

PHP_MINFO_FUNCTION(opentelemetry_distro) {
    opentelemetry::php::printPhpInfo(zend_module);
}

namespace opentelemetry::php {

// Per-thread state (NTS: the only instance; ZTS: one per thread). Process-wide state comes from ProcessState.
static AgentGlobals *createThreadGlobals(std::shared_ptr<ProcessState> const &processState) {
    auto const &logger = processState->logger_;
    auto phpBridge = std::make_shared<PhpBridge>(logger);

    auto hooksStorage = std::make_shared<InstrumentedFunctionHooksStorage_t>();

    auto inferredSpans = std::make_shared<InferredSpans>([interruptFlag = reinterpret_cast<void *>(&EG(vm_interrupt))]() {
#if PHP_VERSION_ID >= 80200
        zend_atomic_bool_store_ex(reinterpret_cast<zend_atomic_bool *>(interruptFlag), true);
#else
        *static_cast<zend_bool *>(interruptFlag) = 1;
#endif
    }, [phpBridge](InferredSpans::time_point_t requestTime, InferredSpans::time_point_t now) {
        phpBridge->callInferredSpans(now - requestTime);
    });

    try {
        return new AgentGlobals(logger, processState->loggerConfigUpdateFunc_, std::move(phpBridge), std::move(hooksStorage), std::move(inferredSpans), processState->coordinatorConfigProvider_, processState->optionValueProvider_, processState->forkableRegistry_, processState->sharedMemory_, processState->processor_, processState->httpTransportAsync_, processState->workerRegistrar_);
    } catch (std::exception const &e) {
        // the thread cannot work without its globals and the callbacks of the engine use them without checking: there is no sensible way to continue
        ELOGF_CRITICAL(logger, MODULE, "Unable to allocate AgentGlobals, terminating. '%s'", e.what());
        std::abort();
    }
}

} // namespace opentelemetry::php

static PHP_GINIT_FUNCTION(opentelemetry_distro) {
    opentelemetry_distro_globals->globals = nullptr;

    auto processState = opentelemetry::php::ProcessState::ensure();
    ELOGF_DEBUG(processState->logger_, MODULE, "%s: GINIT called; parent PID: %d", __FUNCTION__, static_cast<int>(opentelemetry::osutils::getParentProcessId()));

    opentelemetry_distro_globals->globals = opentelemetry::php::createThreadGlobals(processState);
}

PHP_GSHUTDOWN_FUNCTION(opentelemetry_distro) {
    if (opentelemetry_distro_globals->globals) {
        ELOGF_DEBUG(opentelemetry_distro_globals->globals->logger_, MODULE, "%s: GSHUTDOWN called; parent PID: %d", __FUNCTION__, static_cast<int>(opentelemetry::osutils::getParentProcessId()));
        delete opentelemetry_distro_globals->globals;
        opentelemetry_distro_globals->globals = nullptr;
    }
}

zend_module_entry opentelemetry_distro_fake = {STANDARD_MODULE_HEADER,
                                       "opentelemetry", /* Extension name */
                                       nullptr,         /* zend_function_entry */
                                       nullptr,         /* PHP_MINIT - Module initialization */
                                       nullptr,         /* PHP_MSHUTDOWN - Module shutdown */
                                       nullptr,         /* PHP_RINIT - Request initialization */
                                       nullptr,         /* PHP_RSHUTDOWN - Request shutdown */
                                       nullptr,         /* PHP_MINFO - Module info */
                                       "1.4.2",         /* Version */
                                       0,               /* globals size */
                                       nullptr,         /* PHP_MODULE_GLOBALS */
                                       nullptr,         /* PHP_GINIT */
                                       nullptr,         /* PHP_GSHUTDOWN */
                                       nullptr,         /* post deactivate */
                                       STANDARD_MODULE_PROPERTIES_EX};

PHP_MINIT_FUNCTION(opentelemetry_distro) {
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_OFF", logLevel_off, CONST_CS | CONST_PERSISTENT);
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_CRITICAL", logLevel_critical, CONST_CS | CONST_PERSISTENT);
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_ERROR", logLevel_error, CONST_CS | CONST_PERSISTENT);
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_WARNING", logLevel_warning, CONST_CS | CONST_PERSISTENT);
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_INFO", logLevel_info, CONST_CS | CONST_PERSISTENT);
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_DEBUG", logLevel_debug, CONST_CS | CONST_PERSISTENT);
    REGISTER_LONG_CONSTANT("OTEL_PHP_LOG_LEVEL_TRACE", logLevel_trace, CONST_CS | CONST_PERSISTENT);

    opentelemetry::php::processStartup(type, module_number);

    if (OTEL_G(globals)->config_->get().opentelemetry_extension_emulation_enabled) {
        if (OTEL_G(globals)->config_->get().scoped_deps_enabled) {
            opentelemetry_distro_fake.functions = opentelemetry::php::module_functions::opentelemetry_distro_fake_functions;
        }

        if (!zend_register_internal_module(&opentelemetry_distro_fake)) {
            ELOGF_WARNING(OTEL_G(globals)->logger_, MODULE, "Unable to create artificial OpenTelemetry extension - opentelemetry.so extension should be disabled. There might be stability issues.");
        }
    }

    return SUCCESS;
}

PHP_MSHUTDOWN_FUNCTION(opentelemetry_distro) {
    opentelemetry::php::processShutdown(type, module_number);
    opentelemetry::php::ProcessState::processShutdown();
    return SUCCESS;
}

zend_module_entry opentelemetry_distro_module_entry = {STANDARD_MODULE_HEADER,
                                                       "opentelemetry_distro",                                               /* Extension name */
                                                       opentelemetry::php::module_functions::opentelemetry_distro_functions, /* zend_function_entry */
                                                       PHP_MINIT(opentelemetry_distro),
                                                       PHP_MSHUTDOWN(opentelemetry_distro),
                                                       PHP_RINIT(opentelemetry_distro),
                                                       PHP_RSHUTDOWN(opentelemetry_distro),
                                                       PHP_MINFO(opentelemetry_distro),
                                                       OTEL_DISTRO_VERSION,
                                                       PHP_MODULE_GLOBALS(opentelemetry_distro),
                                                       PHP_GINIT(opentelemetry_distro),
                                                       PHP_GSHUTDOWN(opentelemetry_distro),
                                                       opentelemetry_distro_request_postdeactivate,
                                                       STANDARD_MODULE_PROPERTIES_EX};

#   ifdef ZTS
ZEND_TSRMLS_CACHE_DEFINE()
#   endif
extern "C" ZEND_GET_MODULE(opentelemetry_distro)
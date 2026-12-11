
#pragma once

#include "config/OptionValueProviderInterface.h"
#include "ConfigurationSnapshot.h"
#include "LoggerInterface.h"
#include "basic_macros.h"

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace opentelemetry::php {

using namespace std::string_literals;

class ConfigurationManager {
public:
    using configFiles_t = config::OptionValueProviderInterface::configFiles_t;

    struct OptionMetadata  {
        enum type { boolean, string, duration, loglevel, bytes } type;
        size_t offset;
        bool secret = false;
        bool otelNativeOption = false;
    };

    using optionValue_t = std::variant<std::chrono::milliseconds, LogLevel, bool, std::string, std::size_t, std::nullopt_t>;

    ConfigurationManager(std::shared_ptr<LoggerInterface> logger, std::shared_ptr<config::OptionValueProviderInterface> optionValueProvider) : logger_(std::move(logger)), optionValueProvider_(std::move(optionValueProvider)) {
        current_.revision = getNextRevision();
    }

    void update(configFiles_t configFiles = {});

    bool updateIfChanged(ConfigurationSnapshot &snapshot) {
        if (snapshot.revision != current_.revision) {
            snapshot = current_;
            return true;
        }
        return false;
    }

    std::map<std::string, OptionMetadata> const &getOptionMetadata() {
        return options_;
    }

    optionValue_t getOptionValue(std::string_view optionName, ConfigurationSnapshot const &snapshot) const;

    static std::string accessOptionStringValueByMetadata(OptionMetadata const &metadata, ConfigurationSnapshot const &snapshot);

private:
    std::optional<std::string> fetchStringValue(std::string_view name, bool isOtelNativeOption);
    uint64_t getNextRevision();

private:
    std::atomic_uint64_t upcomingConfigRevision_ = 0;
    ConfigurationSnapshot current_;

    std::shared_ptr<LoggerInterface> logger_;
    std::shared_ptr<config::OptionValueProviderInterface> optionValueProvider_;

    // Custom offset calculation for non-standard-layout types
    template <typename T, typename M>
    static constexpr size_t memberOffset(M T::*member) {
        constexpr T object{};
        return reinterpret_cast<size_t>(&(object.*member)) - reinterpret_cast<size_t>(&object);
    }

#define MEMBER_OFFSET(type, member) (reinterpret_cast<size_t>(&((type *)nullptr)->member))

#define BUILD_OTEL_PHP_OPTION_METADATA(optname, type, secret)                  \
    {                                                                          \
        STRINGIFY_HELPER(optname), {                                           \
            type, MEMBER_OFFSET(ConfigurationSnapshot, optname), secret, false \
        }                                                                      \
    }
#define BUILD_OPTION_METADATA(optname, type, secret)                          \
    {                                                                         \
        STRINGIFY_HELPER(optname), {                                          \
            type, MEMBER_OFFSET(ConfigurationSnapshot, optname), secret, true \
        }                                                                     \
    }

    // clang-format off
    std::map<std::string, OptionMetadata> options_ = {
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_BOOTSTRAP_PHP_PART_FILE, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_LOG_FILE, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_LOG_LEVEL, OptionMetadata::type::loglevel, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_LOG_LEVEL_FILE, OptionMetadata::type::loglevel, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_LOG_LEVEL_STDERR, OptionMetadata::type::loglevel, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_LOG_LEVEL_SYSLOG, OptionMetadata::type::loglevel, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_LOG_FEATURES, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_DEBUG_DIAGNOSTICS_FILE, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_MAX_SEND_QUEUE_SIZE, OptionMetadata::type::bytes, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_ASYNC_TRANSPORT, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_ASYNC_TRANSPORT_SHUTDOWN_TIMEOUT, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_COORDINATOR_QUEUE_SEND_TIMEOUT, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_DEBUG_INSTRUMENT_ALL, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_DEBUG_PHP_HOOKS_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_ATTR_HOOKS_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_SCOPED_DEPS_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_INFERRED_SPANS_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_INFERRED_SPANS_REDUCTION_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_INFERRED_SPANS_STACKTRACE_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_INFERRED_SPANS_SAMPLING_INTERVAL, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_INFERRED_SPANS_MIN_DURATION, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_DEPENDENCY_AUTOLOADER_GUARD_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_USER_BOOTSTRAP_PHP_FILE, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPENTELEMETRY_EXTENSION_EMULATION_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_NATIVE_OTLP_SERIALIZER_ENABLED, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_HEADERS, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_ENDPOINT, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_HEARTBEAT_INTERVAL, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_POLLING_INTERVAL, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_SEND_TIMEOUT, OptionMetadata::type::duration, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_SEND_MAX_RETRIES, OptionMetadata::type::bytes, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_SEND_RETRY_DELAY, OptionMetadata::type::duration, false),

        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_INSECURE, OptionMetadata::type::boolean, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_CLIENT_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_CLIENT_KEY, OptionMetadata::type::string, false),
        BUILD_OTEL_PHP_OPTION_METADATA(OTEL_PHP_OPAMP_CLIENT_KEYPASS, OptionMetadata::type::string, true),

        // otel native options
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_INSECURE, OptionMetadata::type::boolean, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_CLIENT_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_CLIENT_KEY, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_CLIENT_KEYPASS, OptionMetadata::type::string, true),

        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_TRACES_INSECURE, OptionMetadata::type::boolean, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_TRACES_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_TRACES_CLIENT_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_TRACES_CLIENT_KEY, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_TRACES_CLIENT_KEYPASS, OptionMetadata::type::string, true),

        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_METRICS_INSECURE, OptionMetadata::type::boolean, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_METRICS_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_METRICS_CLIENT_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_METRICS_CLIENT_KEY, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_METRICS_CLIENT_KEYPASS, OptionMetadata::type::string, true),

        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_LOGS_INSECURE, OptionMetadata::type::boolean, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_LOGS_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_LOGS_CLIENT_CERTIFICATE, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_LOGS_CLIENT_KEY, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_LOGS_CLIENT_KEYPASS, OptionMetadata::type::string, true),

        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_ENDPOINT, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_TRACES_ENDPOINT, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_METRICS_ENDPOINT, OptionMetadata::type::string, false),
        BUILD_OPTION_METADATA(OTEL_EXPORTER_OTLP_LOGS_ENDPOINT, OptionMetadata::type::string, false),
        };

    // clang-format on
};

} // namespace opentelemetry::php

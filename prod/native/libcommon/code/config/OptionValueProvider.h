#pragma once

#include "OptionValueProviderInterface.h"

#include <functional>

namespace opentelemetry::php::config {

class OptionValueProvider : public OptionValueProviderInterface {
public:
    using reader_t = std::function<std::optional<std::string>(std::string_view)>;

    // readEnvValue: reads an environment variable, the default is std::getenv. A host that changes the environment from other threads supplies a reader that synchronizes with them.
    explicit OptionValueProvider(reader_t readIniValue, reader_t readEnvValue = {}) : readIniValue_(std::move(readIniValue)), readEnvValue_(std::move(readEnvValue)) {
    }

    std::optional<std::string> getEnvironmentOptionValue(std::string_view name) override;
    std::optional<std::string> getIniOptionValue(std::string_view name) override;
    std::optional<std::string> getDynamicOptionValue(std::string_view name) override;

    void update(configFiles_t const &configFiles) override {
        // No dynamic options in default provider, so nothing to update
    }

private:
    reader_t readIniValue_;
    reader_t readEnvValue_;
};

}
#pragma once

#include <functional>
#include <memory>

namespace opentelemetry::php {

class LoggerInterface;
struct ConfigurationSnapshot;
namespace config {
class OptionValueProvider;
}
namespace coordinator {
class CoordinatorConfigurationProvider;
class CoordinatorSharedDataQueue;
} // namespace coordinator

// State shared by all threads of the process (in NTS there is only one thread). Created once per process by ensure(), read-only after that.
class ProcessState {
public:
    // Creates the process state on first call (logger, coordinator queue/config provider, forks coordinator process) and returns it on every call.
    // NTS: called from GINIT. ZTS: called from GINIT of the main thread (before MINIT); later calls from other threads return the existing state.
    static std::shared_ptr<ProcessState> ensure();

    // Releases the process-wide reference. Objects stay alive as long as thread globals hold them.
    static void processShutdown();

    std::shared_ptr<LoggerInterface> logger_;
    std::function<void(ConfigurationSnapshot const &)> loggerConfigUpdateFunc_;
    std::shared_ptr<coordinator::CoordinatorSharedDataQueue> sharedDataQueue_;
    std::shared_ptr<coordinator::CoordinatorConfigurationProvider> coordinatorConfigProvider_;
    std::shared_ptr<config::OptionValueProvider> optionValueProvider_;

private:
    ProcessState() = default;
};

} // namespace opentelemetry::php

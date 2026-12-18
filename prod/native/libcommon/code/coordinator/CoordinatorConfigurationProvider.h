#pragma once

#include "LoggerInterface.h"

#include <memory>
#include <string>
#include <utility>

#include <boost/interprocess/anonymous_shared_memory.hpp>
#include <boost/interprocess/mapped_region.hpp>
#include <boost/interprocess/managed_external_buffer.hpp>
#include <boost/interprocess/allocators/allocator.hpp>
#include <boost/interprocess/sync/interprocess_upgradable_mutex.hpp>
#include <boost/interprocess/sync/scoped_lock.hpp>
#include <boost/interprocess/sync/sharable_lock.hpp>
#include <boost/container/map.hpp>
#include <boost/container/string.hpp>
#undef snprintf
#include <boost/signals2.hpp>
#undef snprintf

namespace opentelemetry::php::coordinator {

struct CoordinatorSharedConfig {};

class CoordinatorConfigurationProvider {
public:
    using configFiles_t = std::unordered_map<std::string, std::string>; // filename->content
    using configUpdated_t = boost::signals2::signal<void(configFiles_t const &)>;

    struct SharedData {
        using SegmentManager = boost::interprocess::managed_external_buffer::segment_manager;
        using ShmemString = boost::container::basic_string<char, std::char_traits<char>, boost::interprocess::allocator<char, SegmentManager>>;
        using ShmemAllocator = boost::interprocess::allocator<std::pair<const ShmemString, ShmemString>, SegmentManager>;
        using ConfigFilesMap = boost::container::map<ShmemString, ShmemString, std::less<ShmemString>, ShmemAllocator>;

        boost::interprocess::interprocess_upgradable_mutex mutex;
        uint64_t configRevision;
        ConfigFilesMap configFiles;
        SharedData(const ShmemAllocator &alloc) : configFiles(std::less<ShmemString>(), alloc) {
            configRevision = 1;
        }
    };

    CoordinatorConfigurationProvider(std::shared_ptr<LoggerInterface> logger) : logger_(std::move(logger)), region_(boost::interprocess::anonymous_shared_memory(1024 * 1024)), managedRegion_(boost::interprocess::create_only, region_.get_address(), region_.get_size()) {
        sharedData_ = managedRegion_.construct<SharedData>("SharedData")(managedRegion_.get_segment_manager());

        ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorConfigurationProvider initialized with shared memory region of size {}", region_.get_size());
        ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorConfigurationProvider initialized with managed memory region of size {}", managedRegion_.get_size());
    }

    ~CoordinatorConfigurationProvider() {
    }

    // Copies the config files if the revision in shared memory differs from localRevision and moves localRevision to it.
    // Thread safe: every caller (in ZTS every thread, see CoordinatorConfigurationReader) keeps its own localRevision.
    bool readIfChanged(uint64_t &localRevision, configFiles_t &configFiles) {
        boost::interprocess::sharable_lock<boost::interprocess::interprocess_upgradable_mutex> lock(sharedData_->mutex);
        if (sharedData_->configRevision == localRevision) {
            return false;
        }
        localRevision = sharedData_->configRevision;
        configFiles = getConfigurationNoLock();
        return true;
    }

    void beginConfigurationFetching() {
    }

    std::unordered_map<std::string, std::string> getConfiguration() {
        boost::interprocess::sharable_lock<boost::interprocess::interprocess_upgradable_mutex> lock(sharedData_->mutex);
        return getConfigurationNoLock();
    }

    // stores config files on coordinator process side
    void storeConfigFiles(std::unordered_map<std::string, std::string> const &configFiles) {
        boost::interprocess::scoped_lock<boost::interprocess::interprocess_upgradable_mutex> lock(sharedData_->mutex);
        sharedData_->configRevision++;
        for (const auto &pair : configFiles) {
            SharedData::ShmemAllocator alloc = managedRegion_.get_segment_manager();
            SharedData::ShmemString shmemFileName(std::string_view(pair.first), alloc);
            SharedData::ShmemString shmemFileContent(std::string_view(pair.second), alloc);
            sharedData_->configFiles.insert_or_assign(std::move(shmemFileName), std::move(shmemFileContent));
        }
        ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorConfigurationProvider: stored {} config files, revision: {}", configFiles.size(), sharedData_->configRevision);
    }

private:
    std::unordered_map<std::string, std::string> getConfigurationNoLock() {
        std::unordered_map<std::string, std::string> result;
        for (const auto &pair : sharedData_->configFiles) {
            result.emplace(std::string(pair.first.c_str()), std::string(pair.second.c_str()));
        }
        return result;
    }

    std::shared_ptr<LoggerInterface> logger_;

    boost::interprocess::mapped_region region_;
    boost::interprocess::managed_external_buffer managedRegion_;
    SharedData *sharedData_{nullptr};

};

// Per-thread view of CoordinatorConfigurationProvider. The provider (shared memory) exists once per process, but the config manager that
// has to be updated belongs to a thread (ZTS), so the last seen revision and the watchers live here, in the thread's globals. A thread is
// updated only by itself, from triggerUpdateIfChanged(), and its watchers die with it.
class CoordinatorConfigurationReader {
public:
    using configFiles_t = CoordinatorConfigurationProvider::configFiles_t;
    using configUpdated_t = CoordinatorConfigurationProvider::configUpdated_t;

    CoordinatorConfigurationReader(std::shared_ptr<LoggerInterface> logger, std::shared_ptr<CoordinatorConfigurationProvider> provider) : logger_(std::move(logger)), provider_(std::move(provider)) {
    }

    bool triggerUpdateIfChanged() {
        ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorConfigurationReader: checking for config updates");
        configFiles_t configFiles;
        if (!provider_->readIfChanged(localConfigRevision_, configFiles)) {
            return false;
        }
        ELOG_DEBUG(logger_, COORDINATOR, "CoordinatorConfigurationReader: detected config update to revision {}, notifying {} watchers. Config files: {}", localConfigRevision_, configUpdatedWatchers_.num_slots(), configFiles.size());
        configUpdatedWatchers_(configFiles);
        return true;
    }

    boost::signals2::connection addConfigUpdateWatcher(configUpdated_t::slot_function_type watcher) {
        return configUpdatedWatchers_.connect(std::move(watcher));
    }

    void removeConfigUpdateWatcher(boost::signals2::connection watcher) {
        watcher.disconnect();
    }

    void removeAllConfigUpdateWatchers() {
        configUpdatedWatchers_.disconnect_all_slots();
    }

private:
    std::shared_ptr<LoggerInterface> logger_;
    std::shared_ptr<CoordinatorConfigurationProvider> provider_;
    uint64_t localConfigRevision_ = 0;
    configUpdated_t configUpdatedWatchers_;
};


} // namespace opentelemetry::php::coordinator
#pragma once

#include "LoggerInterface.h"

#include <php.h>
#include <Zend/zend_API.h>
#include <Zend/zend_modules.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace opentelemetry::php {

// PHP calls RINIT of modules in the order of their registration. Modules registered after ours (e.g. the module of a
// zend_extension like ionCube Loader, which is registered after all regular modules) get their RINIT called after ours.
// Some of them install a zend_compile_file hook that needs state set up in their RINIT, so our bootstrap
// (which compiles a PHP file during our RINIT) crashes. This class runs RINIT of the configured modules before ours:
// - it replaces their request_startup_func with a no-op, so PHP does not call them second time,
// - it calls their original request_startup_func itself, at the beginning of our RINIT.
class EarlyModuleRinit {
public:
    static EarlyModuleRinit &getInstance() {
        static EarlyModuleRinit instance;
        return instance;
    }

    // To be called at the very beginning of MINIT, before any early return (also when the distro is disabled or the SAPI is not
    // supported). A module entry can outlive a restart of PHP in the same process (f.e. graceful restart of Apache with mod_php,
    // the library stays loaded) and still has our no-op in request_startup_func. It is put back in zend_post_startup_cb, when
    // the module registry is complete and its pointers are valid (they may be dangling at MSHUTDOWN, the modules registered after
    // ours are destroyed before ours). Also forgets everything saved in the previous startup.
    void restoreReplacedRinits(std::shared_ptr<LoggerInterface> log) {
        reset();
        if (originalRinits().empty()) {
            return;
        }
        log_ = std::move(log);
        installPostStartupCb();
    }

    // To be called in MINIT. Modules of zend extensions are registered after all MINITs, so the lookup is done
    // later, in zend_post_startup_cb (the same hook OPcache uses), which PHP calls after all extensions are started.
    // moduleNames: comma separated list of module names, empty means the feature is disabled
    void scheduleResolve(std::string moduleNames, std::string ourModuleName, std::shared_ptr<LoggerInterface> log) {
        if (moduleNames.empty()) {
            return;
        }
        moduleNames_ = std::move(moduleNames);
        ourModuleName_ = toLower(ourModuleName);
        log_ = std::move(log);
        installPostStartupCb();
    }

    // Forgets the state of the current startup, to be called in MSHUTDOWN. It does not touch the module entries.
    void reset() {
        entries_.clear();
        moduleNames_.clear();
        ourModuleName_.clear();
        previousPostStartupCb_ = nullptr;
        postStartupCbInstalled_ = false;
        log_.reset();
    }

    // To be called at the beginning of our RINIT. When RINIT of a module fails it reports it like PHP does
    // and returns FAILURE, the distro's RINIT must be stopped then (PHP would not call RINIT of the later modules).
    zend_result run() {
        for (auto &entry : entries_) {
            ELOGF_DEBUG(log_, REQUEST, "Calling RINIT of module '%s' before our RINIT", entry.module->name);
            if (entry.originalRinit(entry.module->type, entry.module->module_number) == FAILURE) {
                ELOGF_ERROR(log_, REQUEST, "RINIT of module '%s' called before our RINIT failed", entry.module->name);
                zend_error(E_WARNING, "request_startup() for %s module failed", entry.module->name);
                return FAILURE;
            }
        }
        return SUCCESS;
    }

private:
    using rinitFunc_t = zend_result (*)(int, int);

    struct Entry {
        zend_module_entry *module;
        rinitFunc_t originalRinit;
    };

    void installPostStartupCb() {
        if (postStartupCbInstalled_) {
            return;
        }
        previousPostStartupCb_ = zend_post_startup_cb;
        zend_post_startup_cb = &EarlyModuleRinit::postStartupCb;
        postStartupCbInstalled_ = true;
    }

    static zend_result postStartupCb() {
        auto &self = getInstance();
        self.resolve();
        return self.previousPostStartupCb_ ? self.previousPostStartupCb_() : SUCCESS;
    }

    static zend_result noopRinit(int, int) {
        return SUCCESS;
    }

    // Original RINIT of modules which we replaced with noopRinit. It is kept for the whole life of the process (not cleared in reset()),
    // because a module entry can outlive a restart of PHP and we have to put the original RINIT back then.
    static std::unordered_map<zend_module_entry *, rinitFunc_t> &originalRinits() {
        static std::unordered_map<zend_module_entry *, rinitFunc_t> map;
        return map;
    }

    static std::string toLower(std::string_view s) {
        std::string result(s);
        std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return result;
    }

    static std::vector<std::string> parseNames(std::string_view list) {
        std::vector<std::string> names;
        while (!list.empty()) {
            auto comma = list.find(',');
            auto token = list.substr(0, comma);
            list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);

            auto first = token.find_first_not_of(" \t");
            if (first == std::string_view::npos) {
                continue;
            }
            auto last = token.find_last_not_of(" \t");
            names.push_back(toLower(token.substr(first, last - first + 1)));
        }
        return names;
    }

    // Puts back the original RINIT in modules which still have our no-op from the previous startup of PHP in this process.
    void restoreStaleReplacements() {
        zval *zv;
        ZEND_HASH_FOREACH_VAL(&module_registry, zv) {
            auto *module = static_cast<zend_module_entry *>(Z_PTR_P(zv));
            if (module->request_startup_func != noopRinit) {
                continue;
            }
            auto known = originalRinits().find(module);
            if (known != originalRinits().end()) {
                module->request_startup_func = known->second;
                ELOGF_DEBUG(log_, REQUEST, "Restored RINIT of module '%s' replaced before the restart of PHP", module->name);
            }
        }
        ZEND_HASH_FOREACH_END();
    }

    void resolve() {
        restoreStaleReplacements();

        auto wanted = parseNames(moduleNames_);
        std::vector<Entry> found;
        found.reserve(wanted.size());
        std::vector<size_t> foundWantedIndex;
        std::vector<bool> matched(wanted.size(), false);

        bool afterUs = false;
        zval *zv;
        ZEND_HASH_FOREACH_VAL(&module_registry, zv) {
            auto *module = static_cast<zend_module_entry *>(Z_PTR_P(zv));
            auto name = toLower(module->name);
            if (name == ourModuleName_) {
                afterUs = true;
                continue;
            }
            auto it = std::find(wanted.begin(), wanted.end(), name);
            if (it == wanted.end()) {
                continue;
            }
            matched[static_cast<size_t>(it - wanted.begin())] = true;
            if (!afterUs) {
                ELOGF_DEBUG(log_, REQUEST, "Module '%s' is registered before us, its RINIT already runs earlier", module->name);
                continue;
            }
            if (!module->request_startup_func) {
                ELOGF_DEBUG(log_, REQUEST, "Module '%s' has no RINIT", module->name);
                continue;
            }
            auto original = module->request_startup_func;
            originalRinits()[module] = original;
            found.push_back({module, original});
            foundWantedIndex.push_back(static_cast<size_t>(it - wanted.begin()));
        }
        ZEND_HASH_FOREACH_END();

        for (size_t i = 0; i < wanted.size(); ++i) {
            if (!matched[i]) {
                ELOGF_INFO(log_, REQUEST, "Module '%s' from the list of modules to call RINIT of before our RINIT is not loaded (use the name from [PHP Modules] section of 'php -m')", wanted[i].c_str());
            }
        }

        // keep the order from the configured list
        std::vector<size_t> order(found.size());
        for (size_t i = 0; i < order.size(); ++i) {
            order[i] = i;
        }
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return foundWantedIndex[a] < foundWantedIndex[b]; });

        for (auto i : order) {
            found[i].module->request_startup_func = noopRinit;
            entries_.push_back(found[i]);
            ELOGF_DEBUG(log_, REQUEST, "Module '%s' RINIT will be called before our RINIT", found[i].module->name);
        }
    }

    std::string moduleNames_;
    std::string ourModuleName_;
    std::shared_ptr<LoggerInterface> log_;
    zend_result (*previousPostStartupCb_)(void) = nullptr;
    bool postStartupCbInstalled_ = false;
    std::vector<Entry> entries_;
};

} // namespace opentelemetry::php

#pragma once

#include "AutoZval.h"
#include "LoggerInterface.h"
#include "AttrHooksStorage.h"
#include "InstrumentedFunctionHooksStorage.h"
#include <algorithm>
#include <iterator>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <Zend/zend_observer.h>

namespace opentelemetry::php {

// Which of the observer handlers of this extension are installed for a function.
struct ObservedHandlers {
    bool begin = false;
    bool end = false;
};

// A set of calls (execute_data), the most recent ones are looked up first. Cleared at the end of the request, so that nothing
// that was left by a call interrupted by a fatal error can outlive it.
class CallFrameSet {
public:
    void add(zend_execute_data const *frame) {
        frames_.push_back(frame);
    }

    bool contains(zend_execute_data const *frame) const {
        return std::find(frames_.rbegin(), frames_.rend(), frame) != frames_.rend();
    }

    // returns whether the frame was in the set
    bool remove(zend_execute_data const *frame) {
        if (frames_.empty()) {
            return false;
        }
        auto it = std::find(frames_.rbegin(), frames_.rend(), frame);
        if (it == frames_.rend()) {
            return false;
        }
        frames_.erase(std::next(it).base());
        return true;
    }

    void clear() {
        frames_.clear();
    }

private:
    std::vector<zend_execute_data const *> frames_;
};

// Everything that is registered for functions of a request, dropped when the request ends.
class InstrumentedFunctionHooksStorage_t : public InstrumentedFunctionHooksStorage<zend_ulong, AutoZval> {
public:
    void clear() override {
        InstrumentedFunctionHooksStorage<zend_ulong, AutoZval>::clear();
        AttrHooksStorage::getInstance().clear();
        observedFunctions_.clear();
        lateSlots_.clear();
        slotsBeingInstalled_.clear();
        endHandlerSkipped.clear();
        endHandlerRunning.clear();
        begunFrames.clear();
    }

    // Calls whose begin handler did nothing, the end handler must do nothing as well. The decision is made when the call starts.
    CallFrameSet endHandlerSkipped;
    // Calls whose end handler has started. A fatal error in a post hook does not finish the call: at shutdown Zend runs the
    // end handlers of all calls it still considers open, this one included, which must not run the failed post hook again.
    CallFrameSet endHandlerRunning;
    // Calls of functions with late handlers (see markLate) whose begin handler has run. The end handler does nothing for the other
    // calls of such a function: they started before the handlers were added, so their pre hooks have not run.
    CallFrameSet begunFrames;

    // The observer API decides which handlers a function has once per request and does not tell how many observers are
    // registered, so what was installed by registerObserverHandlers() and ensureObserved() is remembered here. It is keyed by the
    // observer slot (the first begin handler in the run-time cache), not by the function: an internal method and the copy of it
    // that a user subclass gets share the run-time cache, so they share the handlers.
    ObservedHandlers observedFunction(void const *observerSlot) const {
        auto it = observedFunctions_.find(observerSlot);
        return it == observedFunctions_.end() ? ObservedHandlers{} : it->second;
    }

    void setObservedFunction(void const *observerSlot, ObservedHandlers handlers) {
        if (!handlers.begin && !handlers.end) {
            observedFunctions_.erase(observerSlot);
        } else {
            observedFunctions_[observerSlot] = handlers;
        }
    }

    // Forgets everything about a slot, called when the observer API asks about the function again.
    void forgetObservedFunction(void const *observerSlot) {
        observedFunctions_.erase(observerSlot);
        lateSlots_.erase(observerSlot);
    }

    // The handlers of the slot were added after the function had been called, calls that are already running do not have our begin handler.
    void markLate(void const *observerSlot) {
        lateSlots_.insert(observerSlot);
    }

    bool isLate(void const *observerSlot) const {
        return !lateSlots_.empty() && lateSlots_.count(observerSlot) != 0;
    }

    // The slots that Zend is initializing right now (registerObserverHandlers() is running for them). Zend fills the slot after the
    // initializers return, so handlers must not be added to it in the meantime, they would be overwritten. A nested initialization of
    // another function is possible (the initializer can run PHP code), hence a stack.
    void beginInstall(void const *observerSlot) {
        slotsBeingInstalled_.push_back(observerSlot);
    }

    void endInstall(void const *observerSlot) {
        auto it = std::find(slotsBeingInstalled_.rbegin(), slotsBeingInstalled_.rend(), observerSlot);
        if (it != slotsBeingInstalled_.rend()) {
            slotsBeingInstalled_.erase(std::next(it).base());
        }
    }

    bool isBeingInstalled(void const *observerSlot) const {
        return std::find(slotsBeingInstalled_.begin(), slotsBeingInstalled_.end(), observerSlot) != slotsBeingInstalled_.end();
    }

private:
    std::vector<void const *> slotsBeingInstalled_;
    std::unordered_map<void const *, ObservedHandlers> observedFunctions_;
    std::unordered_set<void const *> lateSlots_;
};

bool instrumentFunction(LoggerInterface *log, std::string_view className, std::string_view functionName, zval *callableOnEntry, zval *callableOnExit);
zend_observer_fcall_handlers registerObserverHandlers(zend_execute_data *execute_data);

// Registers registerObserverHandlers() with the observer API. instrumentFunction() adds handlers to functions that have already been called
// only when this has been done: without it the distro is not an observer (it is disabled) and must not touch the handlers of other observers.
void registerObserver();


}

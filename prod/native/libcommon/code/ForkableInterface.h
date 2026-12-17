#pragma once

namespace opentelemetry::php {

// Outermost: prefork runs after the prefork of all Registration forkables of the registry, postfork before their postfork
enum class ForkOrder {
    Registration,
    Outermost,
    Default = Registration,
};

class ForkableInterface {
public:
    virtual ~ForkableInterface() {
    }

    virtual void prefork() = 0;
    virtual void postfork([[maybe_unused]] bool child) = 0;

    virtual ForkOrder forkOrder() const {
        return ForkOrder::Default;
    }
};

}
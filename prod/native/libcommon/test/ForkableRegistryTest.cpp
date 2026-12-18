#include "ForkableRegistry.h"

#include <memory>
#include <string>
#include <vector>
#include <gtest/gtest.h>

namespace opentelemetry::php {

namespace {

class RecordingForkable : public ForkableInterface {
public:
    RecordingForkable(std::string name, std::vector<std::string> &calls, ForkOrder order = ForkOrder::Default) : name_(std::move(name)), calls_(calls), order_(order) {
    }

    void prefork() override {
        calls_.push_back(name_ + ".pre");
    }

    void postfork(bool child) override {
        calls_.push_back(name_ + (child ? ".post_child" : ".post_parent"));
    }

    ForkOrder forkOrder() const override {
        return order_;
    }

private:
    std::string name_;
    std::vector<std::string> &calls_;
    ForkOrder order_;
};

} // namespace

TEST(ForkableRegistryTest, DefaultOrderIsRegistrationOrderInBothPhases) {
    std::vector<std::string> calls;
    ForkableRegistry registry;
    registry.registerForkable(std::make_shared<RecordingForkable>("a", calls));
    registry.registerForkable(std::make_shared<RecordingForkable>("b", calls));

    registry.preFork();
    registry.postFork(true);

    EXPECT_EQ(calls, (std::vector<std::string>{"a.pre", "b.pre", "a.post_child", "b.post_child"}));
}

TEST(ForkableRegistryTest, OutermostIsLastInPreforkAndFirstInPostfork) {
    std::vector<std::string> calls;
    ForkableRegistry registry;
    registry.registerForkable(std::make_shared<RecordingForkable>("outer", calls, ForkOrder::Outermost));
    registry.registerForkable(std::make_shared<RecordingForkable>("a", calls));
    registry.registerForkable(std::make_shared<RecordingForkable>("b", calls));

    registry.preFork();
    registry.postFork(false);

    EXPECT_EQ(calls, (std::vector<std::string>{"a.pre", "b.pre", "outer.pre", "outer.post_parent", "a.post_parent", "b.post_parent"}));
}

TEST(ForkableRegistryTest, ClearRemovesAllForkables) {
    std::vector<std::string> calls;
    ForkableRegistry registry;
    registry.registerForkable(std::make_shared<RecordingForkable>("a", calls));
    registry.registerForkable(std::make_shared<RecordingForkable>("outer", calls, ForkOrder::Outermost));
    registry.clear();

    registry.preFork();
    registry.postFork(true);

    EXPECT_TRUE(calls.empty());
}

} // namespace opentelemetry::php

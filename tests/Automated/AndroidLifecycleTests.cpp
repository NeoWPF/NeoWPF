#include <gtest/gtest.h>

#include <NeoWPF/Platform/Android/AHostLifecycle.h>

#include <chrono>
#include <future>
#include <thread>

namespace {

using NeoWPF::Platform::Android::AHostLifecycle;

TEST(AndroidHostLifecycleTests, CompletesApplicationOnlyOnce)
{
    AHostLifecycle lifecycle;

    EXPECT_TRUE(lifecycle.CompleteApplication());
    EXPECT_FALSE(lifecycle.CompleteApplication());
    EXPECT_EQ(
        lifecycle.GetState(),
        AHostLifecycle::State::ApplicationCompleted);
}

TEST(AndroidHostLifecycleTests, DestroyDrainsCallbacksAndRejectsNewCallbacks)
{
    AHostLifecycle lifecycle;
    ASSERT_TRUE(lifecycle.BeginCallback());

    std::promise<bool> destroyResultPromise;
    auto destroyResult = destroyResultPromise.get_future();
    std::thread destroyThread([&lifecycle, &destroyResultPromise] {
        lifecycle.BeginDestroy();
        destroyResultPromise.set_value(true);
    });

    const auto stateDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (lifecycle.GetState() != AHostLifecycle::State::Destroying &&
           std::chrono::steady_clock::now() < stateDeadline) {
        std::this_thread::yield();
    }

    ASSERT_EQ(lifecycle.GetState(), AHostLifecycle::State::Destroying);
    EXPECT_FALSE(lifecycle.BeginCallback());
    EXPECT_FALSE(lifecycle.CompleteApplication());

    lifecycle.EndCallback();
    ASSERT_EQ(
        destroyResult.wait_for(std::chrono::seconds(1)),
        std::future_status::ready);
    EXPECT_TRUE(destroyResult.get());
    destroyThread.join();
}

TEST(AndroidHostLifecycleTests, ApplicationWaitsUntilTheThreadFinishes)
{
    AHostLifecycle lifecycle;
    std::promise<void> waitStartedPromise;
    auto waitStarted = waitStartedPromise.get_future();
    std::promise<void> waitFinishedPromise;
    auto waitFinished = waitFinishedPromise.get_future();
    std::thread waitThread([&lifecycle, &waitStartedPromise, &waitFinishedPromise] {
        waitStartedPromise.set_value();
        lifecycle.WaitForApp();
        waitFinishedPromise.set_value();
    });

    waitStarted.wait();
    EXPECT_EQ(
        waitFinished.wait_for(std::chrono::milliseconds(1)),
        std::future_status::timeout);
    EXPECT_TRUE(lifecycle.CompleteApplication());
    EXPECT_EQ(
        waitFinished.wait_for(std::chrono::milliseconds(1)),
        std::future_status::timeout);
    lifecycle.MarkThreadFinished();
    ASSERT_EQ(
        waitFinished.wait_for(std::chrono::seconds(1)),
        std::future_status::ready);
    waitThread.join();
}

TEST(AndroidHostLifecycleTests, MarksDestroyedOnlyAfterShutdownAndCallbackDrain)
{
    AHostLifecycle lifecycle;
    ASSERT_TRUE(lifecycle.BeginCallback());

    EXPECT_TRUE(lifecycle.CompleteApplication());
    lifecycle.MarkDestroyed();
    EXPECT_EQ(
        lifecycle.GetState(),
        AHostLifecycle::State::ApplicationCompleted);

    lifecycle.EndCallback();
    lifecycle.BeginDestroy();
    lifecycle.MarkThreadFinished();
    lifecycle.MarkDestroyed();
    EXPECT_EQ(lifecycle.GetState(), AHostLifecycle::State::Destroyed);
}

}

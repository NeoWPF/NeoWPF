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

TEST(AndroidHostLifecycleTests, DestroyClosesAdmissionWithoutWaiting)
{
    AHostLifecycle lifecycle;
    ASSERT_TRUE(lifecycle.BeginCallback());

    lifecycle.BeginDestroy();
    ASSERT_EQ(lifecycle.GetState(), AHostLifecycle::State::Destroying);
    EXPECT_FALSE(lifecycle.BeginCallback());
    EXPECT_FALSE(lifecycle.CompleteApplication());
    EXPECT_FALSE(lifecycle.IsCallbackDrainComplete());

    lifecycle.EndCallback();
    EXPECT_TRUE(lifecycle.IsCallbackDrainComplete());
    EXPECT_EQ(lifecycle.GetState(), AHostLifecycle::State::Destroying);
}

TEST(AndroidHostLifecycleTests, ReaperWaitNotificationDoesNotBlockRetirementRequest)
{
    AHostLifecycle lifecycle;
    std::promise<void> waitStarted;
    std::promise<void> waitFinished;
    auto waitStartedFuture = waitStarted.get_future();
    auto waitFinishedFuture = waitFinished.get_future();
    std::thread waitThread([&lifecycle, &waitStarted, &waitFinished] {
        waitStarted.set_value();
        lifecycle.WaitForThreadFinished();
        waitFinished.set_value();
    });

    waitStartedFuture.wait();
    lifecycle.BeginDestroy();
    EXPECT_EQ(lifecycle.GetState(), AHostLifecycle::State::Destroying);
    EXPECT_FALSE(lifecycle.CompleteApplication());
    lifecycle.MarkThreadFinished();
    waitFinishedFuture.wait();
    waitThread.join();
}

TEST(AndroidHostLifecycleTests, RetirementWaitsForThreadAndCallbackDrain)
{
    AHostLifecycle lifecycle;
    ASSERT_TRUE(lifecycle.BeginCallback());

    std::promise<void> waitStarted;
    std::promise<void> waitFinished;
    auto waitStartedFuture = waitStarted.get_future();
    auto waitFinishedFuture = waitFinished.get_future();
    std::thread waitThread([&lifecycle, &waitStarted, &waitFinished] {
        waitStarted.set_value();
        lifecycle.WaitForRetirement();
        waitFinished.set_value();
    });

    waitStartedFuture.wait();
    lifecycle.BeginDestroy();
    lifecycle.MarkThreadFinished();
    lifecycle.MarkRetirementPumpRequested();
    EXPECT_EQ(
        waitFinishedFuture.wait_for(std::chrono::milliseconds(1)),
        std::future_status::timeout);

    lifecycle.EndCallback();
    waitFinishedFuture.wait();
    waitThread.join();
    EXPECT_EQ(lifecycle.GetState(), AHostLifecycle::State::Destroyed);
}

TEST(AndroidHostLifecycleTests, FailedRetirementRequestRestoresAdmission)
{
    AHostLifecycle lifecycle;

    lifecycle.BeginDestroy();
    lifecycle.CancelDestroy();

    EXPECT_EQ(lifecycle.GetState(), AHostLifecycle::State::Active);
    EXPECT_TRUE(lifecycle.BeginCallback());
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

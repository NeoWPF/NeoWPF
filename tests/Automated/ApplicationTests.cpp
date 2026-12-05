#include <gtest/gtest.h>

#include <NeoWPF/Core/Application/Application.h>
#include <NeoWPF/Core/Application/ApplicationInternal.h>
#include <NeoWPF/Diagnostics/PerformanceMetrics.h>
#include <NeoWPF/Rendering/Renderer.h>
#include <NeoWPF/UI/Animation/AnimationController.h>
#include <NeoWPF/UI/Animation/Definitions/DoubleAnimation.h>
#include <NeoWPF/UI/Animation/Storyboards/Storyboard.h>
#include <NeoWPF/UI/Core/Element/UIElement.h>

#include <chrono>
#include <mutex>

namespace {

class LifecycleTestApplication final : public NeoWPF::Core::Application {
public:
    int initializeCount = 0;
    int quitCount = 0;

protected:
    void InitializeOnLoad() override { ++initializeCount; }
    void OnApplicationQuit() override { ++quitCount; }
};

class ShutdownAnimationApplication final : public NeoWPF::Core::Application {
public:
    explicit ShutdownAnimationApplication(bool& callbackInvoked)
        : m_callbackInvoked(callbackInvoked)
    {
    }

protected:
    void OnApplicationQuit() override
    {
        bool* const callbackInvoked = &m_callbackInvoked;
        NeoWPF::UI::BeginValueAnimation(
            0.0f, 1.0f, 0.000001f,
            [callbackInvoked](float) { *callbackInvoked = true; });
    }

private:
    bool& m_callbackInvoked;
};

TEST(ApplicationTests, LifecycleHooksRunOncePerLifecycle)
{
    auto application = std::make_shared<LifecycleTestApplication>();
    NeoWPF::Core::Application::SetCurrent(application);

    NeoWPF::Core::Application::Initialize();
    EXPECT_EQ(application->initializeCount, 1);
    EXPECT_EQ(application->quitCount, 0);

    NeoWPF::Core::Application::Shutdown();
    EXPECT_EQ(application->quitCount, 1);

    NeoWPF::Core::Application::SetCurrent(application);
    NeoWPF::Core::Application::Initialize();
    EXPECT_EQ(application->initializeCount, 2);

    NeoWPF::Core::Application::Shutdown();
    EXPECT_EQ(application->quitCount, 2);
    NeoWPF::Core::Application::SetCurrent(nullptr);
}

TEST(ApplicationTests, ShutdownClearsActiveAnimationCallbacks)
{
    NeoWPF::Core::Application::Initialize();

    bool callbackInvoked = false;
    ASSERT_NE(
        NeoWPF::UI::BeginValueAnimation(
            0.0f, 1.0f, 1.0f,
            [&callbackInvoked](float) { callbackInvoked = true; }),
        NeoWPF::UI::kInvalidAnimationHandle);

    NeoWPF::Core::Application::Shutdown();
    NeoWPF::UI::Tick();

    EXPECT_FALSE(callbackInvoked);
}

TEST(ApplicationTests, ShutdownClearsAnimationsStartedDuringApplicationQuit)
{
    bool callbackInvoked = false;
    NeoWPF::Core::Application::SetCurrent(
        std::make_shared<ShutdownAnimationApplication>(callbackInvoked));

    NeoWPF::Core::Application::Initialize();
    NeoWPF::Core::Application::Shutdown();
    NeoWPF::Core::Application::Initialize();
    NeoWPF::UI::Tick();

    EXPECT_FALSE(callbackInvoked);

    NeoWPF::Core::Application::Shutdown();
    NeoWPF::Core::Application::SetCurrent(nullptr);
}

TEST(ApplicationTests, DestroyedStoryboardTargetIsNotTicked)
{
    NeoWPF::Core::Application::Initialize();

    auto storyboard = std::make_shared<NeoWPF::UI::Animation::Storyboard>();
    auto animation = std::make_shared<NeoWPF::UI::Animation::DoubleAnimation>();
    animation->SetFrom(0.0f);
    animation->SetTo(1.0f);
    animation->SetDuration(1.0f);
    storyboard->AddChild(
        {}, NeoWPF::UI::UIElement::OpacityProperty().GetName(), animation);

    auto target = std::make_shared<NeoWPF::UI::UIElement>();
    ASSERT_NE(
        NeoWPF::UI::BeginStoryboard(storyboard, target.get()),
        NeoWPF::UI::kInvalidAnimationHandle);

    target.reset();
    NeoWPF::UI::Tick();

    NeoWPF::UI::ResetAnimations();
    NeoWPF::Core::Application::Shutdown();
}

TEST(ApplicationTests, AnimationCallbackCanStopAndStartAnimationsDuringTick)
{
    NeoWPF::Core::Application::Initialize();

    bool callbackInvoked = false;
    NeoWPF::UI::AnimationHandle originalHandle =
        NeoWPF::UI::kInvalidAnimationHandle;
    NeoWPF::UI::AnimationHandle replacementHandle =
        NeoWPF::UI::kInvalidAnimationHandle;
    originalHandle = NeoWPF::UI::BeginValueAnimation(
        0.0f, 1.0f, 0.000001f,
        [&](float) {
            if (callbackInvoked) {
                return;
            }
            callbackInvoked = true;
            NeoWPF::UI::StopAnimation(originalHandle);
            replacementHandle = NeoWPF::UI::BeginValueAnimation(
                0.0f, 1.0f, 1.0f, [](float) {});
        });

    for (int attempt = 0; attempt < 1000 && !callbackInvoked; ++attempt) {
        NeoWPF::UI::Tick();
    }

    EXPECT_TRUE(callbackInvoked);
    EXPECT_NE(replacementHandle, NeoWPF::UI::kInvalidAnimationHandle);

    NeoWPF::UI::ResetAnimations();
    NeoWPF::Core::Application::Shutdown();
}

TEST(ApplicationTests, InitializesSessionWithoutRenderSurface)
{
    NeoWPF::Core::Application::Initialize();

    auto& appState = NeoWPF::Core::GetAppState();
    {
        std::lock_guard<std::mutex> lock(appState.windowSessionsMutex);
        EXPECT_TRUE(appState.windowSessions.empty());
    }
    EXPECT_FALSE(appState.applicationSession.IsActive());
    EXPECT_FALSE(appState.applicationSession.IsShutdown());
    EXPECT_FALSE(NeoWPF::Rendering::Renderer_IsInitialized());
    EXPECT_EQ(
        NeoWPF::Core::Application::Current().GetDeviceCategory(),
        NeoWPF::Core::DeviceCategory::Desktop);

    NeoWPF::Core::Application::Shutdown();
}

TEST(ApplicationTests, ApplicationStartsUnder700msWithColdStartup)
{
    NeoWPF::Diagnostics::PerformanceMetrics::SetEnabled(true);
    NeoWPF::Diagnostics::PerformanceMetrics::SetStartupActionTrackingEnabled(true);

    const auto start = std::chrono::steady_clock::now();
    NeoWPF::Core::Application::Initialize();
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();

    EXPECT_LT(elapsedMs, 700);

    NeoWPF::Diagnostics::PerformanceMetrics::RecordStartup();
    EXPECT_GE(NeoWPF::Diagnostics::PerformanceMetrics::GetStartupElapsedSeconds(), 0.0);

    NeoWPF::Core::Application::Shutdown();
}

TEST(ApplicationTests, StartupActionTrackingCapturesInitializationTiming)
{
    NeoWPF::Diagnostics::PerformanceMetrics::SetEnabled(true);
    NeoWPF::Diagnostics::PerformanceMetrics::SetStartupActionTrackingEnabled(true);

    NeoWPF::Core::Application::Initialize();

    const double initializationSeconds =
        NeoWPF::Diagnostics::PerformanceMetrics::GetStartupActionTotalSeconds("Application.Initialize");

    EXPECT_GT(initializationSeconds, 0.0);

    NeoWPF::Core::Application::Shutdown();
}

TEST(ApplicationTests, StartupMetricsRecordAStableAndNonNegativeValue)
{
    NeoWPF::Diagnostics::PerformanceMetrics::SetEnabled(true);
    NeoWPF::Diagnostics::PerformanceMetrics::SetStartupActionTrackingEnabled(true);

    NeoWPF::Core::Application::Initialize();
    NeoWPF::Diagnostics::PerformanceMetrics::RecordStartup();

    EXPECT_TRUE(NeoWPF::Diagnostics::PerformanceMetrics::HasStartupRecorded());
    EXPECT_GE(NeoWPF::Diagnostics::PerformanceMetrics::GetStartupElapsedSeconds(), 0.0);
    EXPECT_LE(NeoWPF::Diagnostics::PerformanceMetrics::GetStartupElapsedSeconds(), 1.0);

    NeoWPF::Core::Application::Shutdown();
}

} // namespace

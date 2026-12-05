#include <NeoWPF/Platform/Android/AWindowing.h>
#include <NeoWPF/Platform/Android/AWindow.h>

#include <NeoWPF/Core/Application/Application.h>
#include <NeoWPF/Core/Application/ApplicationInternal.h>
#include <NeoWPF/Diagnostics/Logger.h>
#include <NeoWPF/Platform/Android/AEnvironment.h>
#include <NeoWPF/Platform/PlatformUtils.h>
#include <NeoWPF/UI/Controls/Window.h>

#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#include <android/looper.h>
#include <android/configuration.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>
#include <unistd.h>

namespace NeoWPF::Platform::Android {
namespace {

const char* VulkanInstanceExtensions[] = {
    VK_KHR_ANDROID_SURFACE_EXTENSION_NAME,
};

bool CreateVulkanSurface(void*, void* instance, void* window, void*, void* outSurface) noexcept
{
    const VkAndroidSurfaceCreateInfoKHR createInfo{
        VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
        nullptr,
        0,
        static_cast<ANativeWindow*>(window),
    };
    const VkResult result = vkCreateAndroidSurfaceKHR(
        static_cast<VkInstance>(instance), &createInfo, nullptr,
        static_cast<VkSurfaceKHR*>(outSurface));
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
        NeoWPF::Diagnostics::Level::Trace,
        "[Android/Surface] Vulkan factory: instance=%p nativeWindow=%p result=%d surfaceNull=%d",
        instance, window, static_cast<int>(result),
        *static_cast<VkSurfaceKHR*>(outSurface) == VK_NULL_HANDLE ? 1 : 0);
    return result == VK_SUCCESS;
}

void ReleaseQueuedNativeWindow(
    ANativeWindow*& nativeWindow,
    std::int64_t hostId,
    std::uint64_t surfaceLeaseId) noexcept
{
    if (!nativeWindow) {
        return;
    }

    ANativeWindow_release(std::exchange(nativeWindow, nullptr));
    if (!AQueueSurfaceLeaseRelease(hostId, surfaceLeaseId)) {
        NeoWPF::Diagnostics::Catastrophic(
            "Could not queue Android surface lease release: host=%lld lease=%llu",
            static_cast<long long>(hostId),
            static_cast<unsigned long long>(surfaceLeaseId));
    }
}

}

AWindowing::~AWindowing()
{
    Stop();
}

void* AWindowing::CreateWindow(const wchar_t*, int, int,
                               std::shared_ptr<NeoWPF::UI::Window> windowHost)
{
    if (!m_windows.empty() || !m_activityAlive.load(std::memory_order_acquire)) {
        return nullptr;
    }

    auto window = std::make_shared<AWindow>();
    void* const handle = window.get();
    NeoWPF::Core::WindowSession session;
    session.renderSurface.nativeWindowHandle = handle;
    session.renderSurface.Invalidate();
    session.windowHost = windowHost ? std::move(windowHost) : std::make_shared<NeoWPF::UI::Window>();
    {
        auto& app = NeoWPF::Core::GetAppState();
        std::lock_guard<std::mutex> lock(app.windowSessionsMutex);
        session.lifecycle.Deactivate();
        app.windowSessions.push_back(std::move(session));
        app.hasCreatedWindow = true;
    }
    m_windows.push_back(std::move(window));
    return handle;
}

bool AWindowing::GetNativeWindowInfo(
    void* nativeWindowHandle,
    std::uint64_t generationId,
    NeoWPF::Contracts::NativeWindowInfo& outInfo) const noexcept
{
    outInfo = {};
    const auto* window = FindWindow(nativeWindowHandle);
    ANativeWindow* nativeWindow = nullptr;
    std::shared_ptr<void> lifetimeToken;
    if (!window || !window->GetNativeWindow(
            generationId, nativeWindow, lifetimeToken) ||
        !m_activityAlive.load(std::memory_order_acquire)) {
        return false;
    }

    outInfo.system = NeoWPF::Contracts::NativeWindowSystem::Android;
    outInfo.surfaceAlpha = NeoWPF::Contracts::SurfaceAlpha::Opaque;
    outInfo.window = nativeWindow;
    outInfo.vulkanInstanceExtensions = VulkanInstanceExtensions;
    outInfo.vulkanInstanceExtensionCount = std::size(VulkanInstanceExtensions);
    outInfo.createVulkanSurface = &CreateVulkanSurface;
    outInfo.lifetimeToken = std::move(lifetimeToken);
    return true;
}

bool AWindowing::IsWindowAlive(void* nativeWindowHandle) const noexcept
{
    const auto* window = FindWindow(nativeWindowHandle);
    return window && window->HasNativeWindow() &&
        m_activityAlive.load(std::memory_order_acquire);
}

void AWindowing::GetWindowSize(void* nativeWindowHandle,
                               unsigned int& outWidth, unsigned int& outHeight) const noexcept
{
    outWidth = 0;
    outHeight = 0;
    if (const auto* window = FindWindow(nativeWindowHandle)) {
        window->GetSize(outWidth, outHeight);
    }
}

bool AWindowing::GetWindowScaleFactor(void* nativeWindowHandle,
                                      double& outScaleFactor) const noexcept
{
    outScaleFactor = 0.0;
    if (!IsWindowAlive(nativeWindowHandle) ||
        !m_scaleFactorAvailable.load(std::memory_order_acquire)) {
        return false;
    }

    const double scaleFactor = m_scaleFactor.load(std::memory_order_acquire);
    if (!std::isfinite(scaleFactor) || scaleFactor <= 0.0) {
        return false;
    }

    outScaleFactor = scaleFactor;
    return true;
}

bool AWindowing::GetWindowInsets(void* nativeWindowHandle,
                                 NeoWPF::Contracts::WindowInsets& outSafeArea,
                                 NeoWPF::Contracts::WindowInsets& outKeyboard) const noexcept
{
    if (!IsWindowAlive(nativeWindowHandle)) {
        return false;
    }
    outSafeArea = {};
    outKeyboard = {};
    return false;
}

bool AWindowing::GetInputProfile(void* nativeWindowHandle,
                                 NeoWPF::Contracts::InputProfile& outProfile) const noexcept
{
    if (!IsWindowAlive(nativeWindowHandle)) {
        return false;
    }
    outProfile.primaryPointer = NeoWPF::Contracts::PointerPrecision::Coarse;
    outProfile.canHover = false;
    outProfile.hasTouch = true;
    return true;
}

bool AWindowing::SetDensityDpi(int densityDpi) noexcept
{
    if (densityDpi == ACONFIGURATION_DENSITY_DEFAULT) {
        densityDpi = 160;
    }
    if (densityDpi <= 0 || densityDpi == ACONFIGURATION_DENSITY_NONE) {
        m_scaleFactorAvailable.store(false, std::memory_order_release);
        return false;
    }

    m_scaleFactor.store(static_cast<double>(densityDpi) / 160.0,
                        std::memory_order_release);
    m_scaleFactorAvailable.store(true, std::memory_order_release);
    WakeEventPump();
    return true;
}

void AWindowing::ResizeWindow(void*, int, int) noexcept
{
}

void AWindowing::ShowWindow(void*) noexcept
{
}

void AWindowing::HideWindow(void*) noexcept
{
}

void AWindowing::CloseWindow(void* nativeWindowHandle) noexcept
{
    const auto iterator = std::find_if(m_windows.begin(), m_windows.end(),
        [nativeWindowHandle](const auto& window) { return window.get() == nativeWindowHandle; });
    if (iterator == m_windows.end()) {
        return;
    }

    const auto window = *iterator;
    ANativeWindow* nativeWindow = nullptr;
    std::shared_ptr<void> lifetimeToken;
    const auto generationId = window->GenerationId();
    const auto surfaceLeaseId = window->SurfaceLeaseId();
    const bool hasSurface = window->GetNativeWindow(
        generationId, nativeWindow, lifetimeToken);
    if (!NeoWPF::Core::CloseWindowAsync(
            nativeWindowHandle,
            [window, generationId, surfaceLeaseId, hasSurface](
                const NeoWPF::Result<void>& result) {
                if (result.Fail()) {
                    NeoWPF::Diagnostics::Catastrophic(
                        "Android window surface retirement failed: %s",
                        result.Error().c_str());
                    return;
                }
                if (hasSurface && !window->ReleaseNativeWindow(
                                      generationId, surfaceLeaseId)) {
                    NeoWPF::Diagnostics::Catastrophic(
                        "Android window lost its surface lease before retirement");
                }
            })) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android could not close its native window session");
        return;
    }
    m_windows.erase(iterator);
    if (m_windows.empty()) {
        QueueActivityDestroyed();
    }
}

void AWindowing::InvalidateWindow(void*) noexcept
{
    WakeEventPump();
}

bool AWindowing::PumpMessages(std::chrono::milliseconds timeout)
{
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        if (m_stopped) {
            return false;
        }
        if (!m_looper) {
            m_looper = ALooper_prepare(0);
        }
        if (!m_looper) {
            return false;
        }
    }

    const auto boundedTimeout = std::clamp(
        timeout, std::chrono::milliseconds::zero(),
        std::chrono::milliseconds(std::numeric_limits<int>::max()));
    ALooper_pollOnce(static_cast<int>(boundedTimeout.count()), nullptr, nullptr, nullptr);
    {
        ProcessEvents();
    }
    return m_activityAlive.load(std::memory_order_acquire) && !m_windows.empty();
}

int AWindowing::ExitCode() const noexcept
{
    return m_exitCode.load(std::memory_order_acquire);
}

void AWindowing::RequestQuit(int exitCode) noexcept
{
    m_exitCode.store(exitCode, std::memory_order_release);
    QueueActivityDestroyed();
}

void AWindowing::ShowFatalError(const std::wstring&, const std::wstring& message) noexcept
{
    const auto converted = NeoWPF::Platform::WideToUtf8(message);
    NeoWPF::Diagnostics::Catastrophic(
        "%s", converted.Success() ? converted.Value().c_str() : converted.Error().c_str());
}

void AWindowing::SetConsoleVisible(bool) noexcept
{
}

bool AWindowing::IsConsoleVisible() const noexcept
{
    return false;
}

bool AWindowing::QueueSurfaceAvailable(
    ANativeWindow* nativeWindow,
    std::int64_t hostId,
    std::uint64_t surfaceLeaseId,
    unsigned int width,
    unsigned int height) noexcept
{
    if (!nativeWindow || hostId <= 0 || surfaceLeaseId == 0) {
        if (nativeWindow) {
            ANativeWindow_release(nativeWindow);
        }
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        if (!m_activityAlive.load(std::memory_order_acquire)) {
            NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
                NeoWPF::Diagnostics::Level::Trace,
                "[Android/Surface] rejected native window: nativeWindow=%p extent=%ux%u activityAlive=0 queued=%zu",
                nativeWindow, width, height, m_events.size());
            ANativeWindow_release(nativeWindow);
            return false;
        }
        Event event;
        event.type = EventType::SurfaceAvailable;
        event.nativeWindow = nativeWindow;
        event.hostId = hostId;
        event.surfaceLeaseId = surfaceLeaseId;
        event.width = width;
        event.height = height;
        m_events.push_back(std::move(event));
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
            NeoWPF::Diagnostics::Level::Trace,
            "[Android/Surface] queued native window: nativeWindow=%p extent=%ux%u activityAlive=%d queued=%zu",
            nativeWindow, width, height,
            m_activityAlive.load(std::memory_order_relaxed) ? 1 : 0, m_events.size());
    }
    WakeEventPump();
    return true;
}

bool AWindowing::QueueSurfaceDestroyed(std::uint64_t surfaceLeaseId) noexcept
{
    if (surfaceLeaseId == 0) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        if (m_stopped) {
            return false;
        }
        Event event;
        event.type = EventType::SurfaceDestroyed;
        event.surfaceLeaseId = surfaceLeaseId;
        m_events.push_back(std::move(event));
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
            NeoWPF::Diagnostics::Level::Trace,
            "[Android/Surface] queued destroy: lease=%llu stopped=%d queued=%zu",
            static_cast<unsigned long long>(surfaceLeaseId),
            m_stopped ? 1 : 0, m_events.size());
    }
    WakeEventPump();
    return true;
}

bool AWindowing::QueueSurfaceResized(
    std::uint64_t surfaceLeaseId,
    unsigned int width,
    unsigned int height) noexcept
{
    if (surfaceLeaseId == 0) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        if (m_stopped || !m_activityAlive.load(std::memory_order_acquire)) {
            return false;
        }
        Event event;
        event.type = EventType::SurfaceResized;
        event.surfaceLeaseId = surfaceLeaseId;
        event.width = width;
        event.height = height;
        m_events.push_back(std::move(event));
    }
    WakeEventPump();
    return true;
}

void AWindowing::QueueActivityDestroyed() noexcept
{
    m_activityAlive.store(false, std::memory_order_release);
    WakeEventPump();
}

bool AWindowing::HasSurface() const noexcept
{
    return !m_windows.empty() && m_windows.front()->HasNativeWindow();
}

bool AWindowing::WaitForSurface(std::chrono::seconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (m_activityAlive.load(std::memory_order_acquire) && !HasSurface()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        PumpMessages(std::min(remaining, std::chrono::milliseconds(50)));
    }
    return HasSurface();
}

void AWindowing::Stop() noexcept
{
    m_activityAlive.store(false, std::memory_order_release);
    std::deque<Event> pendingEvents;
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        if (m_stopped) {
            return;
        }
        m_looper = nullptr;
        m_stopped = true;
        pendingEvents.swap(m_events);
    }
    for (auto& event : pendingEvents) {
        if (event.nativeWindow) {
            ANativeWindow_release(event.nativeWindow);
            if (!AQueueSurfaceLeaseRelease(
                    event.hostId, event.surfaceLeaseId)) {
                NeoWPF::Diagnostics::Catastrophic(
                    "Could not queue Android surface lease release after event-pump stop");
            }
        }
    }
    for (auto& window : m_windows) {
        window->SetNativeWindow(nullptr, 0, 0, 0);
        window->SetSize(0, 0);
    }
}

AWindow* AWindowing::FindWindow(void* nativeWindowHandle) noexcept
{
    const auto iterator = std::find_if(m_windows.begin(), m_windows.end(),
        [nativeWindowHandle](const auto& window) { return window.get() == nativeWindowHandle; });
    return iterator == m_windows.end() ? nullptr : iterator->get();
}

const AWindow* AWindowing::FindWindow(void* nativeWindowHandle) const noexcept
{
    const auto iterator = std::find_if(m_windows.begin(), m_windows.end(),
        [nativeWindowHandle](const auto& window) { return window.get() == nativeWindowHandle; });
    return iterator == m_windows.end() ? nullptr : iterator->get();
}

void AWindowing::ProcessEvents() noexcept
{
    for (;;) {
        Event event;
        {
            std::lock_guard<std::mutex> lock(m_eventMutex);
            if (m_events.empty()) {
                return;
            }
            event = std::move(m_events.front());
            m_events.pop_front();
        }

        switch (event.type) {
        case EventType::SurfaceAvailable:
            ProcessSurfaceAvailable(event);
            break;
        case EventType::SurfaceResized:
            ProcessSurfaceResized(
                event.surfaceLeaseId, event.width, event.height);
            break;
        case EventType::SurfaceDestroyed:
            ProcessSurfaceDestroyed(event.surfaceLeaseId);
            break;
        }
    }
}

void AWindowing::WakeEventPump() noexcept
{
    std::lock_guard<std::mutex> lock(m_eventMutex);
    if (m_looper) {
        ALooper_wake(m_looper);
    }
}

void AWindowing::ProcessSurfaceAvailable(Event& event) noexcept
{
    AWindow* const window = m_windows.empty() ? nullptr : m_windows.front().get();
    if (!window || !event.nativeWindow) {
        ReleaseQueuedNativeWindow(
            event.nativeWindow, event.hostId, event.surfaceLeaseId);
        return;
    }

    const auto windowOwner = m_windows.front();
    ANativeWindow* previous = nullptr;
    std::shared_ptr<void> previousLifetimeToken;
    const std::uint64_t previousGeneration = window->GenerationId();
    const bool hadPrevious = window->GetCurrentNativeWindow(
        previous, previousLifetimeToken);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
        NeoWPF::Diagnostics::Level::Trace,
        "[Android/Surface] applying native window: windowHandle=%p lease=%llu nativeWindow=%p previous=%p extent=%ux%u replacement=%d",
        window, static_cast<unsigned long long>(event.surfaceLeaseId),
        event.nativeWindow, previous, event.width, event.height,
        previous && previous != event.nativeWindow ? 1 : 0);
    if (hadPrevious && window->SurfaceLeaseId() == event.surfaceLeaseId) {
        if (previous == event.nativeWindow) {
            ANativeWindow_release(event.nativeWindow);
            event.nativeWindow = nullptr;
            window->SetSize(event.width, event.height);
            InvalidateWindow(window);
            return;
        }
        ANativeWindow_release(event.nativeWindow);
        event.nativeWindow = nullptr;
        NeoWPF::Diagnostics::Catastrophic(
            "Android reused a surface lease for a different native window");
        return;
    }

    if (hadPrevious) {
        const auto previousLease = window->SurfaceLeaseId();
        if (window->BeginRetirement(previousGeneration, previousLease)) {
            NeoWPF::Core::ReleaseWindowSurface(
                window,
                previousGeneration,
                [windowOwner, previousGeneration, previousLease](
                    const NeoWPF::Result<void>& result) {
                    if (result.Fail()) {
                        NeoWPF::Diagnostics::Catastrophic(
                            "Android previous surface generation retirement failed: %s",
                            result.Error().c_str());
                        return;
                    }
                    if (!windowOwner->ReleaseNativeWindow(
                            previousGeneration, previousLease)) {
                        NeoWPF::Diagnostics::Catastrophic(
                            "Android previous surface lease disappeared before retirement");
                    }
                });
        }
    }

    std::shared_ptr<NeoWPF::Rendering::RenderSurfaceGeneration> generation;
    try {
        generation =
            std::make_shared<NeoWPF::Rendering::RenderSurfaceGeneration>();
    } catch (const std::exception& exception) {
        ReleaseQueuedNativeWindow(
            event.nativeWindow, event.hostId, event.surfaceLeaseId);
        NeoWPF::Diagnostics::Catastrophic(
            "Android surface generation allocation failed: %s", exception.what());
        return;
    } catch (...) {
        ReleaseQueuedNativeWindow(
            event.nativeWindow, event.hostId, event.surfaceLeaseId);
        NeoWPF::Diagnostics::Catastrophic(
            "Android surface generation allocation failed");
        return;
    }

    ANativeWindow* const incomingNativeWindow =
        std::exchange(event.nativeWindow, nullptr);
    if (!window->SetNativeWindow(
            incomingNativeWindow,
            generation->GetId(),
            event.surfaceLeaseId,
            event.hostId)) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android native window lease allocation failed");
        return;
    }
    event.nativeWindow = nullptr;
    window->SetSize(event.width, event.height);

    if (!NeoWPF::Core::AttachWindowSurface(window, generation)) {
        NeoWPF::Diagnostics::Catastrophic(
            "[Android/Surface] native window attach failed: windowHandle=%p generation=%llu extent=%ux%u",
            window, static_cast<unsigned long long>(generation->GetId()),
            event.width, event.height);
        if (!window->BeginRetirement(
                generation->GetId(), event.surfaceLeaseId) ||
            !window->ReleaseNativeWindow(
                generation->GetId(), event.surfaceLeaseId)) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android failed to release a surface after attach failure");
        }
        return;
    }
    NeoWPF::Core::SetInputRoot(window);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
        NeoWPF::Diagnostics::Level::Trace,
        "[Android/Surface] native window installed: windowHandle=%p nativeWindow=%p generation=%llu extent=%ux%u",
        window, incomingNativeWindow,
        static_cast<unsigned long long>(generation->GetId()),
        event.width, event.height);
    InvalidateWindow(window);
}

void AWindowing::ProcessSurfaceResized(
    std::uint64_t surfaceLeaseId,
    unsigned int width,
    unsigned int height) noexcept
{
    if (m_windows.empty()) {
        return;
    }
    auto* const window = m_windows.front().get();
    if (window->SurfaceLeaseId() != surfaceLeaseId) {
        return;
    }

    window->SetSize(width, height);
    InvalidateWindow(window);
}

void AWindowing::ProcessSurfaceDestroyed(std::uint64_t surfaceLeaseId) noexcept
{
    if (m_windows.empty()) {
        return;
    }
    const auto windowOwner = m_windows.front();
    AWindow* const window = windowOwner.get();
    std::uint64_t generationId = 0;
    if (!window->BeginRetirementForLease(surfaceLeaseId, generationId)) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
            NeoWPF::Diagnostics::Level::Trace,
            "[Android/Surface] ignored stale or duplicate teardown: windowHandle=%p lease=%llu currentLease=%llu",
            window, static_cast<unsigned long long>(surfaceLeaseId),
            static_cast<unsigned long long>(window->SurfaceLeaseId()));
        return;
    }
    ANativeWindow* nativeWindow = nullptr;
    std::shared_ptr<void> lifetimeToken;
    if (window->GetNativeWindow(generationId, nativeWindow, lifetimeToken)) {
        unsigned int width = 0;
        unsigned int height = 0;
        window->GetSize(width, height);
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Platform,
            NeoWPF::Diagnostics::Level::Trace,
            "[Android/Surface] removing native window: windowHandle=%p nativeWindow=%p extent=%ux%u",
            window, nativeWindow, width, height);
        if (!NeoWPF::Core::ReleaseWindowSurface(
                window,
                generationId,
                [windowOwner, generationId, surfaceLeaseId](
                    const NeoWPF::Result<void>& result) {
                    if (result.Fail()) {
                        NeoWPF::Diagnostics::Catastrophic(
                            "Android surface generation retirement failed: %s",
                            result.Error().c_str());
                        return;
                    }
                    if (!windowOwner->ReleaseNativeWindow(
                            generationId, surfaceLeaseId)) {
                        NeoWPF::Diagnostics::Catastrophic(
                            "Android surface lease disappeared before retirement");
                    }
                })) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android surface retirement could not be queued");
        }
    } else {
        NeoWPF::Diagnostics::Catastrophic(
            "Android surface lease lost its native-window generation");
    }
}

}
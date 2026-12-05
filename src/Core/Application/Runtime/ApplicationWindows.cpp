#include <NeoWPF/Core/Application/ApplicationInternal.h>
#include <NeoWPF/Core/Application/Application.h>
#include <NeoWPF/Diagnostics/Logger.h>
#include <NeoWPF/Diagnostics/PerformanceMetrics.h>
#include <NeoWPF/Input/InputManager.h>
#include <NeoWPF/UI/Controls/Window.h>
#include <algorithm>
#include <mutex>

namespace NeoWPF::Core {
namespace {

AppState& App() { return GetAppState(); }

struct DestroyWait {
    std::shared_ptr<SurfaceDestroyRequest> request;
    bool waitForShutdown = false;
};

DestroyWait QueueDestroyLocked(WindowSession& session)
{
    DestroyWait wait;
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
        NeoWPF::Diagnostics::Level::Trace,
        "[Surface] teardown decision: handle=%p host=%p generation=%llu valid=%d active=%d renderThreadInitialized=%d renderThreadShuttingDown=%d pendingDestroys=%zu",
        session.renderSurface.nativeWindowHandle, session.windowHost.get(),
        static_cast<unsigned long long>(session.renderSurface.GetGenerationId()),
        session.renderSurface.IsValid() ? 1 : 0, session.lifecycle.IsActive() ? 1 : 0,
        App().renderThreadInitialized.load() ? 1 : 0,
        App().renderThreadShuttingDown ? 1 : 0, App().pendingSurfaceDestroy.size());
    session.lifecycle.Deactivate();

    const auto surface = session.renderSurface;
    if (surface.IsValid()) {
        surface.Invalidate();
        if (App().renderThreadInitialized.load()) {
            wait.waitForShutdown = App().renderThreadShuttingDown;
            if (!wait.waitForShutdown) {
                wait.request = std::make_shared<SurfaceDestroyRequest>();
                wait.request->surface = surface;
                wait.request->windowHost = session.windowHost;
                App().pendingSurfaceDestroy.push_back(wait.request);
            }
        }
        return wait;
    }

    const auto pending = std::find_if(
        App().pendingSurfaceDestroy.begin(),
        App().pendingSurfaceDestroy.end(),
        [&surface](const auto& request) {
            return request->surface.nativeWindowHandle == surface.nativeWindowHandle &&
                   request->surface.GetGenerationId() == surface.GetGenerationId();
        });
    if (pending != App().pendingSurfaceDestroy.end()) {
        wait.request = *pending;
    } else {
        const auto failed = std::find_if(
            App().failedSurfaceDestroy.begin(),
            App().failedSurfaceDestroy.end(),
            [&surface](const auto& request) {
                return request->surface.nativeWindowHandle ==
                           surface.nativeWindowHandle &&
                       request->surface.GetGenerationId() ==
                           surface.GetGenerationId();
            });
        if (failed != App().failedSurfaceDestroy.end()) {
            wait.request = *failed;
            return wait;
        }
        wait.waitForShutdown = App().renderThreadInitialized.load() &&
            App().renderThreadShuttingDown;
    }
    return wait;
}

NeoWPF::Result<void> WaitDestroy(const DestroyWait& wait)
{
    if (wait.request) {
        {
            std::lock_guard<std::mutex> lock(App().renderRequestMutex);
            App().renderRequested = true;
        }
        App().renderRequestCondition.notify_one();
        std::unique_lock<std::mutex> lock(App().windowSessionsMutex);
        App().surfaceDestroyCondition.wait(lock, [&wait] {
            return wait.request->completed;
        });
        if (!wait.request->result) {
            return NeoWPF::Fail<std::string>{
                "Surface retirement completed without a renderer result"};
        }
        return *wait.request->result;
    } else if (wait.waitForShutdown) {
        std::unique_lock<std::mutex> lock(App().windowSessionsMutex);
        App().surfaceDestroyCondition.wait(lock, [] {
            return !App().renderThreadInitialized.load();
        });
        if (!App().renderShutdownResult) {
            return NeoWPF::Fail<std::string>{
                "Renderer shutdown completed without a result"};
        }
        return *App().renderShutdownResult;
    }
    return NeoWPF::Success<void>{};
}

}

bool ReleaseWindowSurface(
    void* handle,
    std::uint64_t generationId,
    std::function<void(const NeoWPF::Result<void>&)> completion)
{
    if (!handle || generationId == 0) {
        return false;
    }

    const bool asynchronous = static_cast<bool>(completion);
    DestroyWait wait;
    std::optional<NeoWPF::Result<void>> completedResult;
    {
        std::lock_guard<std::mutex> lock(App().windowSessionsMutex);
        const auto session = std::find_if(
            App().windowSessions.begin(), App().windowSessions.end(),
            [handle, generationId](const WindowSession& candidate) {
                return candidate.renderSurface.nativeWindowHandle == handle &&
                    candidate.renderSurface.GetGenerationId() == generationId;
            });
        if (session == App().windowSessions.end()) {
            NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
                NeoWPF::Diagnostics::Level::Trace,
                "[Surface] release lookup missed: handle=%p generation=%llu sessionCount=%zu",
                handle, static_cast<unsigned long long>(generationId),
                App().windowSessions.size());
            return false;
        }
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
            NeoWPF::Diagnostics::Level::Trace,
            "[Surface] release requested: handle=%p host=%p generation=%llu valid=%d active=%d renderThreadInitialized=%d pendingDestroys=%zu",
            handle, session->windowHost.get(),
            static_cast<unsigned long long>(session->renderSurface.GetGenerationId()),
            session->renderSurface.IsValid() ? 1 : 0, session->lifecycle.IsActive() ? 1 : 0,
            App().renderThreadInitialized.load() ? 1 : 0, App().pendingSurfaceDestroy.size());
        wait = QueueDestroyLocked(*session);
        if (completion) {
            if (wait.request) {
                if (wait.request->completed) {
                    completedResult = wait.request->result
                        ? *wait.request->result
                        : NeoWPF::Result<void>{
                              NeoWPF::Fail<std::string>{
                                  "Surface retirement completed without a renderer result"}};
                } else {
                    wait.request->completions.push_back(std::move(completion));
                }
            } else if (wait.waitForShutdown) {
                App().renderShutdownCompletions.push_back(
                    std::move(completion));
            } else {
                completedResult = NeoWPF::Success<void>{};
            }
        }
    }

    if (asynchronous && completedResult) {
        if (completion) {
            completion(*completedResult);
        }
        return completedResult->Success();
    }
    if (asynchronous && wait.request) {
        {
            std::lock_guard<std::mutex> lock(App().renderRequestMutex);
            App().renderRequested = true;
        }
        App().renderRequestCondition.notify_one();
        return true;
    }
    if (asynchronous && wait.waitForShutdown) {
        return true;
    }

    auto result = WaitDestroy(wait);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
        NeoWPF::Diagnostics::Level::Trace,
        "[Surface] release finished: handle=%p success=%d sessionRetained=1",
        handle, result.Success() ? 1 : 0);
    if (result.Fail()) {
        NeoWPF::Diagnostics::Catastrophic(
            "Surface generation retirement failed: %s", result.Error().c_str());
    }
    return result.Success();
}

void BeginWindowSurfacesShutdown()
{
    {
        std::lock_guard<std::mutex> lock(App().windowSessionsMutex);
        for (auto& session : App().windowSessions) {
            QueueDestroyLocked(session);
        }
    }

    {
        std::lock_guard<std::mutex> lock(App().renderRequestMutex);
        App().renderRequested = true;
    }
    App().renderRequestCondition.notify_one();
}

bool AttachWindowSurface(
    void* handle,
    std::shared_ptr<NeoWPF::Rendering::RenderSurfaceGeneration> generation)
{
    if (!handle || !generation || !generation->IsActive()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(App().windowSessionsMutex);
    const auto session = std::find_if(
        App().windowSessions.begin(), App().windowSessions.end(),
        [handle](const WindowSession& candidate) {
            return candidate.renderSurface.nativeWindowHandle == handle;
        });
    if (session == App().windowSessions.end()) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
            NeoWPF::Diagnostics::Level::Trace,
            "[Surface] attach lookup missed: handle=%p sessionCount=%zu", handle,
            App().windowSessions.size());
        return false;
    }
    if (session->lifecycle.IsShutdown() || session->renderSurface.IsValid()) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
            NeoWPF::Diagnostics::Level::Trace,
            "[Surface] attach rejected: handle=%p host=%p shutdown=%d active=%d valid=%d generation=%llu",
            handle, session->windowHost.get(), session->lifecycle.IsShutdown() ? 1 : 0,
            session->lifecycle.IsActive() ? 1 : 0, session->renderSurface.IsValid() ? 1 : 0,
            static_cast<unsigned long long>(session->renderSurface.GetGenerationId()));
        return false;
    }

    session->renderSurface = NeoWPF::Rendering::RenderSurface{};
    session->renderSurface.nativeWindowHandle = handle;
    session->renderSurface.generation = std::move(generation);
    session->width = 0;
    session->height = 0;
    session->needsLayout = true;
    session->commandListInitialized = false;
    const bool activated = session->lifecycle.Activate();
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application,
        NeoWPF::Diagnostics::Level::Trace,
        "[Surface] attach result=%s: handle=%p host=%p generation=%llu active=%d commandListReady=%d",
        activated ? "complete" : "failed", handle, session->windowHost.get(),
        static_cast<unsigned long long>(session->renderSurface.GetGenerationId()),
        session->lifecycle.IsActive() ? 1 : 0, session->commandListInitialized ? 1 : 0);
    return activated;
}

bool CloseWindow(void* handle)
{
    NEO_WPF_ACTION("Application.CloseWindow");

    if (!handle) {
        return false;
    }

    std::shared_ptr<NeoWPF::UI::Window> windowHost;
    DestroyWait destroyWait;
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(App().windowSessionsMutex);
        auto it = std::find_if(App().windowSessions.begin(), App().windowSessions.end(), [handle](const WindowSession& windowSession) {
            return windowSession.renderSurface.nativeWindowHandle == handle;
        });
        if (it != App().windowSessions.end()) {
            windowHost = it->windowHost;
            it->lifecycle.Shutdown();
            destroyWait = QueueDestroyLocked(*it);
            App().windowSessions.erase(it);
            removed = true;
        }
    }

    if (!removed) {
        return false;
    }

    auto result = WaitDestroy(destroyWait);

    if (windowHost) {
        NeoWPF::Input::InputManager::GetInstance().NotifyVisualTreeReplaced(windowHost.get());
    }

    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application, NeoWPF::Diagnostics::Level::Info, "CloseWindow");

    if (result.Fail()) {
        NeoWPF::Diagnostics::Catastrophic(
            "Window surface retirement failed during close: %s",
            result.Error().c_str());
    }
    return result.Success();
}

bool CloseWindowAsync(
    void* handle,
    std::function<void(const NeoWPF::Result<void>&)> completion)
{
    NEO_WPF_ACTION("Application.CloseWindow");

    if (!handle) {
        return false;
    }

    std::shared_ptr<NeoWPF::UI::Window> windowHost;
    DestroyWait destroyWait;
    std::optional<NeoWPF::Result<void>> completedResult;
    {
        std::lock_guard<std::mutex> lock(App().windowSessionsMutex);
        auto it = std::find_if(
            App().windowSessions.begin(), App().windowSessions.end(),
            [handle](const WindowSession& windowSession) {
                return windowSession.renderSurface.nativeWindowHandle == handle;
            });
        if (it == App().windowSessions.end()) {
            return false;
        }

        windowHost = it->windowHost;
        it->lifecycle.Shutdown();
        destroyWait = QueueDestroyLocked(*it);
        if (completion) {
            if (destroyWait.request) {
                if (destroyWait.request->completed) {
                    completedResult = destroyWait.request->result
                        ? *destroyWait.request->result
                        : NeoWPF::Result<void>{
                              NeoWPF::Fail<std::string>{
                                  "Surface retirement completed without a renderer result"}};
                } else {
                    destroyWait.request->completions.push_back(
                        std::move(completion));
                }
            } else if (destroyWait.waitForShutdown) {
                App().renderShutdownCompletions.push_back(
                    std::move(completion));
            } else {
                completedResult = NeoWPF::Success<void>{};
            }
        }
        App().windowSessions.erase(it);
    }

    if (windowHost) {
        NeoWPF::Input::InputManager::GetInstance().NotifyVisualTreeReplaced(
            windowHost.get());
    }

    NeoWPF::Diagnostics::Log(
        NeoWPF::Diagnostics::Category::Application,
        NeoWPF::Diagnostics::Level::Info,
        "CloseWindow");

    if (completedResult) {
        if (completion) {
            completion(*completedResult);
        }
        return completedResult->Success();
    }

    if (destroyWait.request) {
        {
            std::lock_guard<std::mutex> lock(App().renderRequestMutex);
            App().renderRequested = true;
        }
        App().renderRequestCondition.notify_one();
        return true;
    }
    if (destroyWait.waitForShutdown) {
        return true;
    }

    return true;
}

}

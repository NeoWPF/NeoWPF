/*
Apache 2.0 License — Copyright (c) 2026 Asterin Digital
See LICENSE file in the project root for full license text.
*/

/*
Do not include this in your project!
This is a NeoWPF internal header file.
Include the master umbrella instead via #include <NeoWPF/NeoWPF.h>
*/

#pragma once

#include <NeoWPF/Contracts/IWindowing.h>

#include <android/looper.h>
#include <android/native_window.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace NeoWPF::Platform::Android {

class AWindow;

/*
    @summary
    Provides the single Android host window and pumps Activity events.

    @internal
*/
class AWindowing final : public NeoWPF::Contracts::IWindowing {
public:
    ~AWindowing() override;

    /*
        @summary
        Creates the single stable Android window record.

        @param title
        Window title, ignored by Android.

        @param width
        Requested width, ignored until the surface reports its size.

        @param height
        Requested height, ignored until the surface reports its size.

        @param windowHost
        Optional UI content host.

        @returns
        The stable window handle, or null if one already exists.

        @internal
    */
    void* CreateWindow(const wchar_t* title, int width, int height,
                       std::shared_ptr<NeoWPF::UI::Window> windowHost = nullptr) override;

    /*
        @summary
        Fills Vulkan surface information for a live Android surface.

        @param nativeWindowHandle
        Stable Android window handle.

        @param outInfo
        Receives native Vulkan surface information.

        @returns
        True when a surface is currently available.

        @internal
    */
    bool GetNativeWindowInfo(void* nativeWindowHandle,
                             std::uint64_t generationId,
                             NeoWPF::Contracts::NativeWindowInfo& outInfo) const noexcept override;

    /*
        @summary
        Indicates whether the Activity still owns the window.

        @param nativeWindowHandle
        Stable Android window handle.

        @internal
    */
    bool IsWindowAlive(void* nativeWindowHandle) const noexcept override;

    /*
        @summary
        Reads the most recently reported surface size.

        @param nativeWindowHandle
        Stable Android window handle.

        @param outWidth
        Receives the surface width.

        @param outHeight
        Receives the surface height.

        @internal
    */
    void GetWindowSize(void* nativeWindowHandle, unsigned int& outWidth,
                       unsigned int& outHeight) const noexcept override;

    /*
        @summary
        Returns the Android density scale for a live window.

        @param nativeWindowHandle
        Stable Android window handle.

        @param outScaleFactor
        Receives the physical-pixel scale.

        @returns
        True when the density scale is available.

        @internal
    */
    bool GetWindowScaleFactor(void* nativeWindowHandle,
                              double& outScaleFactor) const noexcept override;
    bool GetWindowInsets(void* nativeWindowHandle,
                         NeoWPF::Contracts::WindowInsets& outSafeArea,
                         NeoWPF::Contracts::WindowInsets& outKeyboard) const noexcept override;
    bool GetInputProfile(void* nativeWindowHandle,
                         NeoWPF::Contracts::InputProfile& outProfile) const noexcept override;

    /*
        @summary
        Updates the density scale from the current Activity configuration.

        @param densityDpi
        Current display density in dots per inch.

        @returns
        True when the supplied density is valid.

        @internal
    */
    bool SetDensityDpi(int densityDpi) noexcept;

    /*
        @summary
        Android surface dimensions are controlled by the Activity.

        @internal
    */
    void ResizeWindow(void* nativeWindowHandle, int width, int height) noexcept override;
    /*
        @summary
        Android visibility is controlled by the Activity.

        @internal
    */
    void ShowWindow(void* nativeWindowHandle) noexcept override;
    /*
        @summary
        Android visibility is controlled by the Activity.

        @internal
    */
    void HideWindow(void* nativeWindowHandle) noexcept override;

    /*
        @summary
        Closes and removes the supplied Android window.

        @param nativeWindowHandle
        Stable Android window handle.

        @internal
    */
    void CloseWindow(void* nativeWindowHandle) noexcept override;

    /*
        @summary
        Wakes the Android application event pump.

        @internal
    */
    void InvalidateWindow(void* nativeWindowHandle) noexcept override;

    /*
        @summary
        Processes queued surface lifecycle events.

        @param timeout
        Maximum time to wait for an event.

        @returns
        True while the Activity and window remain alive.

        @internal
    */
    bool PumpMessages(std::chrono::milliseconds timeout) override;

    /*
        @summary
        Returns the last requested application exit code.

        @internal
    */
    int ExitCode() const noexcept override;
    /*
        @summary
        Requests that the Android application loop stop.

        @internal
    */
    void RequestQuit(int exitCode) noexcept override;
    /*
        @summary
        Logs an Android platform error.

        @internal
    */
    void ShowFatalError(const std::wstring& title, const std::wstring& message) noexcept override;
    /*
        @summary
        Console visibility is unsupported on Android.

        @internal
    */
    void SetConsoleVisible(bool visible) noexcept override;
    /*
        @summary
        Console visibility is unsupported on Android.

        @internal
    */
    bool IsConsoleVisible() const noexcept override;

    /*
        @summary
        Queues an acquired surface reference for the application thread to own.

        @param nativeWindow
        Acquired native surface reference; ownership transfers to this object.

        @param hostId
        Process host identifier associated with the lease.

        @param surfaceLeaseId
        Java surface lease identifier paired with its destruction callback.

        @param width
        Surface width in pixels.

        @param height
        Surface height in pixels.

        @internal
    */
    bool QueueSurfaceAvailable(ANativeWindow* nativeWindow,
                               std::int64_t hostId,
                               std::uint64_t surfaceLeaseId,
                               unsigned int width, unsigned int height) noexcept;

    /*
        @summary
        Queues a size update for an already registered surface lease.

        @param surfaceLeaseId
        Java surface lease identifier.

        @param width
        Surface width in pixels.

        @param height
        Surface height in pixels.

        @returns
        True when the resize event was queued.

        @internal
    */
    bool QueueSurfaceResized(std::uint64_t surfaceLeaseId,
                             unsigned int width, unsigned int height) noexcept;

    /*
        @summary
        Queues teardown for the specified surface lease.

        @param surfaceLeaseId
        Java surface lease identifier.

        @returns
        True when the retirement event was queued.

        @internal
    */
    bool QueueSurfaceDestroyed(std::uint64_t surfaceLeaseId) noexcept;

    /*
        @summary
        Signals that the Activity is being destroyed.

        @internal
    */
    void QueueActivityDestroyed() noexcept;

    /*
        @summary
        Indicates whether the window has received a native surface.

        @internal
    */
    bool HasSurface() const noexcept;

    /*
        @summary
        Pumps queued events until a surface arrives, the Activity stops, or timeout expires.

        @param timeout
        Maximum time to wait for the first surface.

        @returns
        True when a surface becomes available.

        @internal
    */
    bool WaitForSurface(std::chrono::seconds timeout);

    /*
        @summary
        Stops event processing and releases surfaces after rendering has stopped.

        @internal
    */
    void Stop() noexcept;

private:
    enum class EventType {
        SurfaceAvailable,
        SurfaceResized,
        SurfaceDestroyed,
    };

    struct Event {
        EventType type = EventType::SurfaceDestroyed;
        ANativeWindow* nativeWindow = nullptr;
        std::int64_t hostId = 0;
        std::uint64_t surfaceLeaseId = 0;
        unsigned int width = 0;
        unsigned int height = 0;
    };

    /*
        @summary
        Finds a mutable Android window by its stable handle.

        @internal
    */
    AWindow* FindWindow(void* nativeWindowHandle) noexcept;
    /*
        @summary
        Finds a const Android window by its stable handle.

        @internal
    */
    const AWindow* FindWindow(void* nativeWindowHandle) const noexcept;
    /*
        @summary
        Processes queued Android Activity events.

        @internal
    */
    void ProcessEvents() noexcept;
    /*
        @summary
        Applies a newly available Android surface to the window.

        @internal
    */
    void ProcessSurfaceAvailable(Event& event) noexcept;
    /*
        @summary
        Applies a size update to the matching current surface lease.

        @internal
    */
    void ProcessSurfaceResized(
        std::uint64_t surfaceLeaseId,
        unsigned int width,
        unsigned int height) noexcept;
    /*
        @summary
        Releases the current Android surface after rendering stops.

        @internal
    */
    void ProcessSurfaceDestroyed(std::uint64_t surfaceLeaseId) noexcept;
    /*
        @summary
        Wakes the application thread's looper for queued events.

        @internal
    */
    void WakeEventPump() noexcept;
    std::vector<std::shared_ptr<AWindow>> m_windows;
    std::atomic<bool> m_activityAlive{true};
    std::atomic<int> m_exitCode{0};
    std::atomic<double> m_scaleFactor{0.0};
    std::atomic<bool> m_scaleFactorAvailable{false};
    mutable std::mutex m_eventMutex;
    std::deque<Event> m_events;
    ALooper* m_looper = nullptr;
    bool m_stopped = false;
};

}
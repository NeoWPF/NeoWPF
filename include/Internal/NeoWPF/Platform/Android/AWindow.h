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

#include <android/native_window.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

namespace NeoWPF::Platform::Android {

/*
    @summary
    Retains the Android native surface and its pixel dimensions.

    @internal
*/
class AWindow final {
public:
    ~AWindow();

    /*
        @summary
        Returns the retained native surface for the requested generation.

        @param generationId
        Exact native surface generation.

        @param outNativeWindow
        Receives the acquired native window pointer.

        @param outLifetimeToken
        Receives a lease that keeps the native window alive.

        @internal
    */
    bool GetNativeWindow(std::uint64_t generationId,
                         ANativeWindow*& outNativeWindow,
                         std::shared_ptr<void>& outLifetimeToken) const noexcept;

    /*
        @summary
        Returns the currently retained native surface and a lifetime lease.

        @param outNativeWindow
        Receives the native window pointer.

        @param outLifetimeToken
        Receives a lease that keeps the native window alive.

        @internal
    */
    bool GetCurrentNativeWindow(ANativeWindow*& outNativeWindow,
                                std::shared_ptr<void>& outLifetimeToken) const noexcept;

    /*
        @summary
        Indicates whether a native surface is currently retained.

        @internal
    */
    bool HasNativeWindow() const noexcept;

    /*
        @summary
        Returns the current native surface generation identifier.

        @internal
    */
    std::uint64_t GenerationId() const noexcept;

    /*
        @summary
        Returns the Java lease identifier for the current native surface.

        @internal
    */
    std::uint64_t SurfaceLeaseId() const noexcept;

    /*
        @summary
        Replaces the retained native surface and takes ownership of its reference.

        @param nativeWindow
        Acquired Android native window, or null.

        @param generationId
        Native surface generation identifier.

        @param surfaceLeaseId
        Java surface lease identifier, or zero when clearing the window.

        @internal
    */
    bool SetNativeWindow(ANativeWindow* nativeWindow,
                         std::uint64_t generationId,
                         std::uint64_t surfaceLeaseId) noexcept;

    /*
        @summary
        Sets the current surface dimensions in pixels.

        @param width
        Surface width.

        @param height
        Surface height.

        @internal
    */
    void SetSize(unsigned int width, unsigned int height) noexcept;

    /*
        @summary
        Returns the current surface dimensions in pixels.

        @param width
        Receives the surface width.

        @param height
        Receives the surface height.

        @internal
    */
    void GetSize(unsigned int& width, unsigned int& height) const noexcept;

private:
    mutable std::mutex m_nativeWindowMutex;
    std::shared_ptr<ANativeWindow> m_nativeWindow;
    std::uint64_t m_generationId = 0;
    std::uint64_t m_surfaceLeaseId = 0;
    std::atomic<std::uint64_t> m_size{0};
};

}
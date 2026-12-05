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
#include <unordered_map>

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
        Marks the generation for a Java lease for retirement.

        @param surfaceLeaseId
        Java surface lease identifier.

        @param outGenerationId
        Receives the native surface generation identifier.

        @returns
        True when retirement was newly marked.

        @internal
    */
    bool BeginRetirementForLease(std::uint64_t surfaceLeaseId,
                                 std::uint64_t& outGenerationId) noexcept;
    /*
        @summary
        Marks an exact native surface generation for retirement once.

        @param generationId
        Exact native surface generation.

        @param surfaceLeaseId
        Java surface lease identifier.

        @returns
        True when retirement was newly marked.

        @internal
    */
    bool BeginRetirement(std::uint64_t generationId,
                         std::uint64_t surfaceLeaseId) noexcept;

    /*
        @summary
        Releases one native surface generation after renderer retirement.

        @param generationId
        Exact native surface generation.

        @param surfaceLeaseId
        Java lease identifier paired with the generation.

        @internal
    */
    bool ReleaseNativeWindow(std::uint64_t generationId,
                             std::uint64_t surfaceLeaseId) noexcept;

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
        Adds a native surface generation and makes it current.

        @param nativeWindow
        Acquired Android native window, or null.

        @param generationId
        Native surface generation identifier.

        @param surfaceLeaseId
        Java surface lease identifier, or zero when clearing the window.

        @param hostId
        Process host identifier associated with the lease.

        @internal
    */
    bool SetNativeWindow(ANativeWindow* nativeWindow,
                         std::uint64_t generationId,
                         std::uint64_t surfaceLeaseId,
                         std::int64_t hostId) noexcept;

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
    struct NativeWindowLease {
        std::shared_ptr<ANativeWindow> nativeWindow;
        std::uint64_t surfaceLeaseId = 0;
        bool retiring = false;
    };

    mutable std::mutex m_nativeWindowMutex;
    std::unordered_map<std::uint64_t, NativeWindowLease> m_nativeWindows;
    std::uint64_t m_currentGenerationId = 0;
    std::atomic<std::uint64_t> m_size{0};
};

}
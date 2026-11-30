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

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace NeoWPF::Rendering {

struct RenderSurfaceKey {
    void* nativeWindowHandle = nullptr;
    std::uint64_t generationId = 0;

    /*
        @summary
        Compares both the stable window handle and its surface generation.

        @internal
    */
    bool operator==(const RenderSurfaceKey& other) const noexcept
    {
        return nativeWindowHandle == other.nativeWindowHandle &&
            generationId == other.generationId;
    }
};

struct RenderSurfaceKeyHash {
    /*
        @summary
        Computes a hash for a native window and surface generation pair.

        @internal
    */
    std::size_t operator()(const RenderSurfaceKey& key) const noexcept
    {
        const auto handleHash = std::hash<void*>{}(key.nativeWindowHandle);
        const auto generationHash = std::hash<std::uint64_t>{}(key.generationId);
        return handleHash ^ (generationHash + 0x9e3779b9u +
                             (handleHash << 6) + (handleHash >> 2));
    }
};

/*
    @summary
    Tracks whether one native surface generation can still be used.

    @internal
*/
class RenderSurfaceGeneration {
public:
    using UseLock = std::shared_lock<std::shared_mutex>;
    using DestructionLock = std::unique_lock<std::shared_mutex>;

    RenderSurfaceGeneration() noexcept
        : m_id(s_nextId.fetch_add(1, std::memory_order_relaxed))
    {
    }

    /*
        @summary
        Returns the unique identifier for this surface generation.

        @internal
    */
    std::uint64_t GetId() const noexcept { return m_id; }

    /*
        @summary
        Indicates whether the native surface remains usable.

        @internal
    */
    bool IsActive() const noexcept { return m_active.load(std::memory_order_acquire); }

    /*
        @summary
        Acquires shared access while the surface generation remains active.

        @internal
    */
    UseLock TryAcquireUse() const
    {
        UseLock lock(m_usageMutex);
        return IsActive() ? std::move(lock) : UseLock{};
    }

    /*
        @summary
        Acquires exclusive access for surface destruction.

        @internal
    */
    DestructionLock LockForDestruction()
    {
        DestructionLock lock(m_usageMutex);
        m_active.store(false, std::memory_order_release);
        return lock;
    }

    /*
        @summary
        Invalidates this surface generation for future rendering work.

        @internal
    */
    void Invalidate() noexcept
    {
        m_active.store(false, std::memory_order_release);
    }

private:
    inline static std::atomic<std::uint64_t> s_nextId{1};
    const std::uint64_t m_id;
    mutable std::shared_mutex m_usageMutex;
    std::atomic<bool> m_active{true};
};

/*
    @summary
    Identifies the native target used by a rendering operation.

    @internal
*/
struct RenderSurface {
    void* nativeWindowHandle = nullptr;
    std::shared_ptr<RenderSurfaceGeneration> generation = std::make_shared<RenderSurfaceGeneration>();

    /*
        @summary
        Indicates whether this surface generation can still be used.

        @internal
    */
    bool IsValid() const noexcept
    {
        return nativeWindowHandle && generation && generation->IsActive();
    }

    /*
        @summary
        Acquires shared access while this surface generation remains active.

        @internal
    */
    RenderSurfaceGeneration::UseLock TryAcquireUse() const
    {
        return generation ? generation->TryAcquireUse() : RenderSurfaceGeneration::UseLock{};
    }

    /*
        @summary
        Acquires exclusive access for destruction of this surface.

        @internal
    */
    RenderSurfaceGeneration::DestructionLock LockForDestruction() const
    {
        return generation
            ? generation->LockForDestruction()
            : RenderSurfaceGeneration::DestructionLock{};
    }

    /*
        @summary
        Returns the unique identifier for this surface generation.

        @internal
    */
    std::uint64_t GetGenerationId() const noexcept
    {
        return generation ? generation->GetId() : 0;
    }

    /*
        @summary
        Invalidates this surface generation for all copied surface values.

        @internal
    */
    void Invalidate() const noexcept
    {
        if (generation) {
            generation->Invalidate();
        }
    }

    /*
        @summary
        Returns the exact key for this surface generation.

        @internal
    */
    RenderSurfaceKey GetKey() const noexcept
    {
        return {nativeWindowHandle, GetGenerationId()};
    }
};

}

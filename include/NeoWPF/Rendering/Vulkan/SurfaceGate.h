/*
Apache 2.0 License — Copyright (c) 2026 Asterin Digital
See LICENSE file in the project root for full license text.
*/

#pragma once

/*
Do not include this in your project!
This is a NeoWPF internal header file.
Include the master umbrella instead via #include <NeoWPF/NeoWPF.h>
*/

#include <cstdint>
#include <unordered_map>

namespace NeoWPF::Rendering::Vulkan {

/*
    @summary
    Tracks Vulkan surface creation for each native window.

    @internal
*/
class SurfaceGate final {
public:
    /*
        @summary
        Describes the native window surface creation state.

        @internal
    */
    enum class State : std::uint8_t {
        NotCreated,
        CreationPending,
        Created,
    };

    /*
        @summary
        Reserves a native window for one surface generation.

        @param nativeWindowHandle
        The native window identity.

        @param generation
        The surface generation requesting creation.

        @returns
        True when creation can begin.

        @internal
    */
    bool BeginCreation(void* nativeWindowHandle, std::uint64_t generation)
    {
        if (!nativeWindowHandle || generation == 0) {
            return false;
        }

        return m_states.emplace(
            nativeWindowHandle, Entry{generation, State::CreationPending}).second;
    }

    /*
        @summary
        Marks a matching pending generation as created.

        @param nativeWindowHandle
        The native window identity.

        @param generation
        The surface generation being completed.

        @returns
        True when the state changed.

        @internal
    */
    bool MarkCreated(void* nativeWindowHandle, std::uint64_t generation) noexcept
    {
        const auto iterator = m_states.find(nativeWindowHandle);
        if (iterator == m_states.end() ||
            iterator->second.generation != generation ||
            iterator->second.state != State::CreationPending) {
            return false;
        }

        iterator->second.state = State::Created;
        return true;
    }

    /*
        @summary
        Clears the state for a matching surface generation.

        @param nativeWindowHandle
        The native window identity.

        @param generation
        The surface generation being cleared.

        @returns
        True when the state was cleared.

        @internal
    */
    bool MarkNotCreated(void* nativeWindowHandle, std::uint64_t generation) noexcept
    {
        const auto iterator = m_states.find(nativeWindowHandle);
        if (iterator == m_states.end() || iterator->second.generation != generation) {
            return false;
        }

        m_states.erase(iterator);
        return true;
    }

    /*
        @summary
        Gets the state for a matching native window generation.

        @param nativeWindowHandle
        The native window identity.

        @param generation
        The surface generation to query.

        @returns
        The current state, or NotCreated when no matching state exists.

        @internal
    */
    State GetState(void* nativeWindowHandle, std::uint64_t generation) const noexcept
    {
        const auto iterator = m_states.find(nativeWindowHandle);
        if (iterator == m_states.end() || iterator->second.generation != generation) {
            return State::NotCreated;
        }

        return iterator->second.state;
    }

private:
    struct Entry {
        std::uint64_t generation;
        State state;
    };

    std::unordered_map<void*, Entry> m_states;
};

}

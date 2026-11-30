/*
Apache 2.0 License — Copyright (c) 2026 Asterin Digital
See LICENSE file in the project root for full license text.
*/

#pragma once

#include <condition_variable>
#include <cstddef>
#include <mutex>

namespace NeoWPF::Platform::Android {

class AHostLifecycle final {
public:
    enum class State {
        Active,
        ApplicationCompleted,
        Destroying,
        Destroyed,
    };

    bool BeginCallback() noexcept;
    void EndCallback() noexcept;
    bool CompleteApplication() noexcept;
    void MarkThreadFinished() noexcept;
    void BeginDestroy() noexcept;
    void WaitForApp() noexcept;
    void MarkDestroyed() noexcept;
    bool IsDestroying() const noexcept;
    State GetState() const noexcept;

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::size_t m_inFlightCallbacks = 0;
    State m_state = State::Active;
    bool m_applicationFinished = false;
    bool m_threadFinished = false;
};

}

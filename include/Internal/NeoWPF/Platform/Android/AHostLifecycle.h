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

    /*
        @summary
        Acquires a callback lease.

        @returns
        True when callback admission is accepted.

        @internal
    */
    bool BeginCallback() noexcept;
    /*
        @summary
        Releases a callback lease.

        @internal
    */
    void EndCallback() noexcept;
    /*
        @summary
        Marks the application entry as completed.

        @returns
        True when the Activity should finish.

        @internal
    */
    bool CompleteApplication() noexcept;
    /*
        @summary
        Marks the application thread as finished.

        @internal
    */
    void MarkThreadFinished() noexcept;
    /*
        @summary
        Closes callback admission and starts retirement.

        @internal
    */
    void BeginDestroy() noexcept;
    /*
        @summary
        Restores callback admission after a failed retirement request.

        @internal
    */
    void CancelDestroy() noexcept;
    /*
        @summary
        Waits for the application thread from a worker thread.

        @internal
    */
    void WaitForThreadFinished() noexcept;
    /*
        @summary
        Waits for the application thread and callback leases to drain.

        @internal
    */
    void WaitForRetirement() noexcept;
    /*
        @summary
        Marks that the Android event pump received the retirement request.

        @internal
    */
    void MarkRetirementPumpRequested() noexcept;
    /*
        @summary
        Marks the host as fully destroyed.

        @internal
    */
    void MarkDestroyed() noexcept;
    /*
        @summary
        Reports whether callback admission is closed.

        @returns
        True when retirement or destruction has started.

        @internal
    */
    bool IsDestroying() const noexcept;
    /*
        @summary
        Reports whether callback leases have drained.

        @returns
        True when no callback lease is active.

        @internal
    */
    bool IsCallbackDrainComplete() const noexcept;
    /*
        @summary
        Gets the current lifecycle state.

        @returns
        The lifecycle state.

        @internal
    */
    State GetState() const noexcept;

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::size_t m_inFlightCallbacks = 0;
    State m_state = State::Active;
    bool m_applicationFinished = false;
    bool m_threadFinished = false;
    bool m_retirementPumpRequested = false;
};

}

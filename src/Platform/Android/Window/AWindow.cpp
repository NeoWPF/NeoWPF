#include <NeoWPF/Platform/Android/AWindow.h>
#include <NeoWPF/Platform/Android/AEnvironment.h>
#include <NeoWPF/Diagnostics/Logger.h>

namespace NeoWPF::Platform::Android {

AWindow::~AWindow()
{
    SetNativeWindow(nullptr, 0, 0, 0);
}

bool AWindow::GetNativeWindow(
    std::uint64_t generationId,
    ANativeWindow*& outNativeWindow,
    std::shared_ptr<void>& outLifetimeToken) const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    const auto iterator = m_nativeWindows.find(generationId);
    if (iterator == m_nativeWindows.end()) {
        outNativeWindow = nullptr;
        outLifetimeToken.reset();
        return false;
    }

    outNativeWindow = iterator->second.nativeWindow.get();
    outLifetimeToken = iterator->second.nativeWindow;
    return true;
}

bool AWindow::GetCurrentNativeWindow(
    ANativeWindow*& outNativeWindow,
    std::shared_ptr<void>& outLifetimeToken) const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    const auto iterator = m_nativeWindows.find(m_currentGenerationId);
    if (iterator == m_nativeWindows.end()) {
        outNativeWindow = nullptr;
        outLifetimeToken.reset();
        return false;
    }

    outNativeWindow = iterator->second.nativeWindow.get();
    outLifetimeToken = iterator->second.nativeWindow;
    return true;
}

bool AWindow::BeginRetirementForLease(
    std::uint64_t surfaceLeaseId,
    std::uint64_t& outGenerationId) noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    for (auto& [generationId, lease] : m_nativeWindows) {
        if (lease.surfaceLeaseId == surfaceLeaseId && !lease.retiring) {
            lease.retiring = true;
            outGenerationId = generationId;
            return true;
        }
    }

    outGenerationId = 0;
    return false;
}

bool AWindow::BeginRetirement(
    std::uint64_t generationId,
    std::uint64_t surfaceLeaseId) noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    const auto iterator = m_nativeWindows.find(generationId);
    if (iterator == m_nativeWindows.end() ||
        iterator->second.surfaceLeaseId != surfaceLeaseId ||
        iterator->second.retiring) {
        return false;
    }

    iterator->second.retiring = true;
    return true;
}

bool AWindow::ReleaseNativeWindow(
    std::uint64_t generationId,
    std::uint64_t surfaceLeaseId) noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    const auto iterator = m_nativeWindows.find(generationId);
    if (iterator == m_nativeWindows.end() ||
        iterator->second.surfaceLeaseId != surfaceLeaseId ||
        !iterator->second.retiring) {
        return false;
    }

    m_nativeWindows.erase(iterator);
    if (m_currentGenerationId == generationId) {
        m_currentGenerationId = 0;
        m_size.store(0, std::memory_order_release);
    }
    return true;
}

bool AWindow::HasNativeWindow() const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    return m_nativeWindows.find(m_currentGenerationId) != m_nativeWindows.end();
}

std::uint64_t AWindow::GenerationId() const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    return m_currentGenerationId;
}

std::uint64_t AWindow::SurfaceLeaseId() const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    const auto iterator = m_nativeWindows.find(m_currentGenerationId);
    return iterator == m_nativeWindows.end()
        ? 0
        : iterator->second.surfaceLeaseId;
}

bool AWindow::SetNativeWindow(
    ANativeWindow* nativeWindow,
    std::uint64_t generationId,
    std::uint64_t surfaceLeaseId,
    std::int64_t hostId) noexcept
{
    if (!nativeWindow) {
        std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
        m_nativeWindows.clear();
        m_currentGenerationId = 0;
        m_size.store(0, std::memory_order_release);
        return true;
    }

    if (generationId == 0 || surfaceLeaseId == 0 || hostId <= 0) {
        return false;
    }

    std::shared_ptr<ANativeWindow> nativeWindowLease;
    try {
        nativeWindowLease = std::shared_ptr<ANativeWindow>(
            nativeWindow, [hostId, surfaceLeaseId](ANativeWindow* window) {
                ANativeWindow_release(window);
                if (!AQueueSurfaceLeaseRelease(hostId, surfaceLeaseId)) {
                    NeoWPF::Diagnostics::Catastrophic(
                        "Could not queue Android surface lease release: host=%lld lease=%llu",
                        static_cast<long long>(hostId),
                        static_cast<unsigned long long>(surfaceLeaseId));
                }
            });
    } catch (...) {
        return false;
    }

    try {
        std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
        const auto [iterator, inserted] = m_nativeWindows.emplace(
            generationId,
            NativeWindowLease{std::move(nativeWindowLease), surfaceLeaseId});
        if (!inserted) {
            return false;
        }
        m_currentGenerationId = iterator->first;
    } catch (...) {
        return false;
    }

    return true;
}

void AWindow::SetSize(unsigned int width, unsigned int height) noexcept
{
    const auto size = (static_cast<std::uint64_t>(width) << 32) | height;
    m_size.store(size, std::memory_order_release);
}

void AWindow::GetSize(unsigned int& width, unsigned int& height) const noexcept
{
    const auto size = m_size.load(std::memory_order_acquire);
    width = static_cast<unsigned int>(size >> 32);
    height = static_cast<unsigned int>(size);
}

}
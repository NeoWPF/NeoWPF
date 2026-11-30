#include <NeoWPF/Platform/Android/AWindow.h>

namespace NeoWPF::Platform::Android {

AWindow::~AWindow()
{
    SetNativeWindow(nullptr, 0, 0);
}

bool AWindow::GetNativeWindow(
    std::uint64_t generationId,
    ANativeWindow*& outNativeWindow,
    std::shared_ptr<void>& outLifetimeToken) const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    if (!m_nativeWindow || m_generationId != generationId) {
        outNativeWindow = nullptr;
        outLifetimeToken.reset();
        return false;
    }

    outNativeWindow = m_nativeWindow.get();
    outLifetimeToken = m_nativeWindow;
    return true;
}

bool AWindow::GetCurrentNativeWindow(
    ANativeWindow*& outNativeWindow,
    std::shared_ptr<void>& outLifetimeToken) const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    if (!m_nativeWindow) {
        outNativeWindow = nullptr;
        outLifetimeToken.reset();
        return false;
    }

    outNativeWindow = m_nativeWindow.get();
    outLifetimeToken = m_nativeWindow;
    return true;
}

bool AWindow::HasNativeWindow() const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    return static_cast<bool>(m_nativeWindow);
}

std::uint64_t AWindow::GenerationId() const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    return m_generationId;
}

std::uint64_t AWindow::SurfaceLeaseId() const noexcept
{
    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    return m_surfaceLeaseId;
}

bool AWindow::SetNativeWindow(
    ANativeWindow* nativeWindow,
    std::uint64_t generationId,
    std::uint64_t surfaceLeaseId) noexcept
{
    std::shared_ptr<ANativeWindow> nativeWindowLease;
    if (nativeWindow) {
        try {
            nativeWindowLease = std::shared_ptr<ANativeWindow>(
                nativeWindow, [](ANativeWindow* window) {
                    ANativeWindow_release(window);
                });
        } catch (...) {
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(m_nativeWindowMutex);
    m_nativeWindow = std::move(nativeWindowLease);
    m_generationId = nativeWindow ? generationId : 0;
    m_surfaceLeaseId = nativeWindow ? surfaceLeaseId : 0;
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
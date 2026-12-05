#include <NeoWPF/Rendering/Vulkan/VulkanRendering.h>

#include <NeoWPF/Contracts/IWindowing.h>
#include <NeoWPF/Diagnostics/Logger.h>
#include <NeoWPF/Platform/PlatformRegistry.h>
#include <NeoWPF/Rendering/Geometry/Clipping.h>
#include <NeoWPF/Rendering/Renderer.h>
#include <NeoWPF/Rendering/Vulkan/SurfaceAlpha.h>

#include <algorithm>
#include <any>
#include <cstring>
#include <limits>
#include <vector>

namespace NeoWPF::Rendering::Vulkan {
namespace {

const char* VkResultName(VkResult result)
{
    switch (result) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_INCOMPLETE: return "VK_INCOMPLETE";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_VALIDATION_FAILED_EXT: return "VK_ERROR_VALIDATION_FAILED_EXT";
    default: return "VK_RESULT_UNKNOWN";
    }
}

bool HasExtension(const std::vector<VkExtensionProperties>& extensions, const char* name)
{
    return std::any_of(extensions.begin(), extensions.end(), [name](const auto& extension) {
        return std::strcmp(extension.extensionName, name) == 0;
    });
}

}

VulkanRendering::WindowContext* VulkanRendering::FindWindowContext(
    const NeoWPF::Rendering::RenderSurfaceKey& key) noexcept
{
    std::lock_guard<std::mutex> lock(m_windowContextsMutex);
    const auto iterator = m_windowContexts.find(key);
    return iterator == m_windowContexts.end() ? nullptr : iterator->second.get();
}

const VulkanRendering::WindowContext* VulkanRendering::FindWindowContext(
    const NeoWPF::Rendering::RenderSurfaceKey& key) const noexcept
{
    std::lock_guard<std::mutex> lock(m_windowContextsMutex);
    const auto iterator = m_windowContexts.find(key);
    return iterator == m_windowContexts.end() ? nullptr : iterator->second.get();
}

VulkanRendering::WindowContext* VulkanRendering::FirstWindowContext() noexcept
{
    std::lock_guard<std::mutex> lock(m_windowContextsMutex);
    return m_windowContexts.empty() ? nullptr : m_windowContexts.begin()->second.get();
}

const VulkanRendering::WindowContext* VulkanRendering::FirstWindowContext() const noexcept
{
    std::lock_guard<std::mutex> lock(m_windowContextsMutex);
    return m_windowContexts.empty() ? nullptr : m_windowContexts.begin()->second.get();
}

bool VulkanRendering::InitializeDevice(const NeoWPF::Rendering::RenderSurface& surface)
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    void* nativeWindowHandle = surface.nativeWindowHandle;
    if (!nativeWindowHandle) {
        return false;
    }
    if (m_initialized) {
        return true;
    }

    NeoWPF::Contracts::NativeWindowInfo windowInfo;
    auto* platform = NeoWPF::Platform::CurrentPlatform();
    if (!platform || !platform->Windowing().GetNativeWindowInfo(
            nativeWindowHandle, surface.GetGenerationId(), windowInfo) ||
        !windowInfo.window || !windowInfo.createVulkanSurface) {
        NeoWPF::Diagnostics::Catastrophic(
            "[Vulkan] Invalid surface factory: platform=%p window=%p display=%p callback=%p",
            platform, windowInfo.window, windowInfo.display,
            reinterpret_cast<void*>(windowInfo.createVulkanSurface));
        return false;
    }
    NeoWPF::Diagnostics::LogInfo(
        "[Vulkan] Native window info: system=%d window=%p display=%p requestedExtensions=%zu",
        static_cast<int>(windowInfo.system), windowInfo.window, windowInfo.display,
        windowInfo.vulkanInstanceExtensionCount);

    std::uint32_t extensionCount = 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Instance extension count query failed: %s (%d)",
                                      VkResultName(result), static_cast<int>(result));
        return false;
    }
    std::vector<VkExtensionProperties> extensions(extensionCount);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, extensions.data());
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Instance extension list query failed: %s (%d)",
                                      VkResultName(result), static_cast<int>(result));
        return false;
    }
    NeoWPF::Diagnostics::LogInfo("[Vulkan] Available instance extensions: %u", extensionCount);
    for (const auto& extension : extensions) {
        NeoWPF::Diagnostics::LogInfo("[Vulkan] Available extension: %s", extension.extensionName);
    }
    if (!HasExtension(extensions, VK_KHR_SURFACE_EXTENSION_NAME)) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Required extension unavailable: %s", VK_KHR_SURFACE_EXTENSION_NAME);
        return false;
    }

    const VkApplicationInfo applicationInfo{
        VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "NeoWPF", VK_MAKE_VERSION(1, 0, 0),
        "NeoWPF Vulkan backend", VK_MAKE_VERSION(1, 0, 0), VK_API_VERSION_1_0};
    std::vector<const char*> instanceExtensions;
    instanceExtensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    for (std::size_t index = 0; index < windowInfo.vulkanInstanceExtensionCount; ++index) {
        NeoWPF::Diagnostics::LogInfo("[Vulkan] Checking platform extension: %s",
            windowInfo.vulkanInstanceExtensions[index] ? windowInfo.vulkanInstanceExtensions[index] : "<null>");
        if (windowInfo.vulkanInstanceExtensions[index] &&
            HasExtension(extensions, windowInfo.vulkanInstanceExtensions[index])) {
            instanceExtensions.push_back(windowInfo.vulkanInstanceExtensions[index]);
        } else {
            NeoWPF::Diagnostics::Catastrophic("[Vulkan] Required platform instance extension unavailable: %s",
                windowInfo.vulkanInstanceExtensions[index] ? windowInfo.vulkanInstanceExtensions[index] : "<null>");
            return false;
        }
    }
    const VkInstanceCreateInfo instanceCreateInfo{
        VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        nullptr,
        0,
        &applicationInfo,
        0,
        nullptr,
        static_cast<std::uint32_t>(instanceExtensions.size()),
        instanceExtensions.data()
    };

    NeoWPF::Diagnostics::LogInfo(
        "[Vulkan] Creating instance: extensions=%u layers=%u apiVersion=%u.%u.%u",
        instanceCreateInfo.enabledExtensionCount,
        instanceCreateInfo.enabledLayerCount,
        VK_VERSION_MAJOR(applicationInfo.apiVersion), VK_VERSION_MINOR(applicationInfo.apiVersion),
        VK_VERSION_PATCH(applicationInfo.apiVersion));

    for (std::uint32_t i = 0; i < instanceCreateInfo.enabledExtensionCount; ++i) {
        NeoWPF::Diagnostics::LogInfo(
            "[Vulkan] Enabled instance extension[%u]: %s",
            i,
            instanceCreateInfo.ppEnabledExtensionNames[i]);
    }

    const VkResult instanceResult = vkCreateInstance(&instanceCreateInfo, nullptr, &m_instance);
    if (instanceResult != VK_SUCCESS) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] vkCreateInstance failed: %s (%d)",
            VkResultName(instanceResult), static_cast<int>(instanceResult));
        return false;
    }
    NeoWPF::Diagnostics::LogInfo("[Vulkan] Instance created: %p", static_cast<void*>(m_instance));

    VkSurfaceKHR compatibilitySurface = VK_NULL_HANDLE;
    NeoWPF::Diagnostics::LogInfo("[Vulkan] Creating temporary surface for device selection");
    const bool compatibilitySurfaceCreated = windowInfo.createVulkanSurface(
            windowInfo.vulkanSurfaceUserData, m_instance, windowInfo.window,
            windowInfo.display, &compatibilitySurface);
    if (!compatibilitySurfaceCreated || compatibilitySurface == VK_NULL_HANDLE) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Temporary surface creation failed");
        if (compatibilitySurface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(m_instance, compatibilitySurface, nullptr);
        }
        const auto shutdownResult = ShutdownDevice();
        if (shutdownResult.Fail()) {
            NeoWPF::Diagnostics::Catastrophic(
                "[Vulkan] Initialization cleanup failed: %s",
                shutdownResult.Error().c_str());
        }
        return false;
    }

    if (!InitializeDeviceForSurface(compatibilitySurface)) {
        if (compatibilitySurface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(m_instance, compatibilitySurface, nullptr);
        }
        const auto shutdownResult = ShutdownDevice();
        if (shutdownResult.Fail()) {
            NeoWPF::Diagnostics::Catastrophic(
                "[Vulkan] Initialization cleanup failed: %s",
                shutdownResult.Error().c_str());
        }
        return false;
    }
    vkDestroySurfaceKHR(m_instance, compatibilitySurface, nullptr);
    m_initialized = true;
    NeoWPF::Diagnostics::LogInfo("[Vulkan] Device initialization complete");
    return true;
}

bool VulkanRendering::CreateSurface(const NeoWPF::Rendering::RenderSurface& surface)
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Vulkan/Surface] create request: handle=%p generation=%llu deviceInitialized=%d",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()), m_initialized ? 1 : 0);
    if (!m_initialized || !surface.nativeWindowHandle) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Vulkan/Surface] create rejected: handle=%p generation=%llu deviceInitialized=%d",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()), m_initialized ? 1 : 0);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_windowContextsMutex);
        if (m_windowContexts.find(surface.GetKey()) != m_windowContexts.end()) {
            NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
                NeoWPF::Diagnostics::Level::Trace,
                "[Vulkan/Surface] create reuses context: handle=%p generation=%llu contextCount=%zu",
                surface.nativeWindowHandle,
                static_cast<unsigned long long>(surface.GetGenerationId()), m_windowContexts.size());
            return true;
        }
    }
    const auto generation = surface.GetGenerationId();
    if (!m_surfaceCreationGate.BeginCreation(surface.nativeWindowHandle, generation)) {
        const auto state = m_surfaceCreationGate.GetState(
            surface.nativeWindowHandle, generation);
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Vulkan/Surface] create rejected by native-window gate: handle=%p generation=%llu state=%d",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(generation),
            static_cast<int>(state));
        return false;
    }
    struct CreationStateGuard {
        SurfaceGate& gate;
        void* nativeWindowHandle;
        std::uint64_t generation;
        bool completed = false;

        ~CreationStateGuard()
        {
            if (!completed) {
                gate.MarkNotCreated(nativeWindowHandle, generation);
            }
        }
    } creationStateGuard{m_surfaceCreationGate, surface.nativeWindowHandle, generation};

    NeoWPF::Contracts::NativeWindowInfo windowInfo;
    auto* platform = NeoWPF::Platform::CurrentPlatform();
    if (!platform || !platform->Windowing().GetNativeWindowInfo(
            surface.nativeWindowHandle, surface.GetGenerationId(), windowInfo) ||
        !windowInfo.window || !windowInfo.createVulkanSurface) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Invalid surface factory for rendering surface");
        return false;
    }
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Vulkan/Surface] native target: handle=%p generation=%llu system=%d window=%p display=%p alpha=%d extensions=%zu factory=%p",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()),
        static_cast<int>(windowInfo.system), windowInfo.window, windowInfo.display,
        static_cast<int>(windowInfo.surfaceAlpha), windowInfo.vulkanInstanceExtensionCount,
        reinterpret_cast<void*>(windowInfo.createVulkanSurface));

    auto context = std::make_shared<WindowContext>();
    context->transparent = windowInfo.surfaceAlpha == NeoWPF::Contracts::SurfaceAlpha::Premultiplied;
    context->nativeWindowLifetimeToken = std::move(windowInfo.lifetimeToken);
    const bool nativeSurfaceCreated = windowInfo.createVulkanSurface(
            windowInfo.vulkanSurfaceUserData, m_instance, windowInfo.window,
            windowInfo.display, &context->surface);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Vulkan/Surface] native factory result: handle=%p generation=%llu created=%d surfaceNull=%d",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()),
        nativeSurfaceCreated ? 1 : 0, context->surface == VK_NULL_HANDLE ? 1 : 0);
    if (!nativeSurfaceCreated || context->surface == VK_NULL_HANDLE) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Platform surface creation failed");
        if (context->surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(m_instance, context->surface, nullptr);
        }
        return false;
    }
    if (!CreateSwapchainResources(*context, 1, 1)) {
        NeoWPF::Diagnostics::Catastrophic("[Vulkan] Swapchain resource creation failed for rendering surface");
        DestroySwapchainResources(*context);
        vkDestroySurfaceKHR(m_instance, context->surface, nullptr);
        return false;
    }
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Vulkan/Surface] context ready: handle=%p generation=%llu extent=%ux%u format=%d imageCount=%zu framebufferCount=%zu commandBufferCount=%zu commandPoolReady=%d transparent=%d",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()),
        context->swapchainExtent.width, context->swapchainExtent.height,
        static_cast<int>(context->swapchainFormat), context->swapchainImages.size(),
        context->framebuffers.size(), context->commandBuffers.size(),
        context->commandPool != VK_NULL_HANDLE ? 1 : 0, context->transparent ? 1 : 0);
    bool contextInserted = false;
    {
        std::lock_guard<std::mutex> lock(m_windowContextsMutex);
        contextInserted = m_windowContexts.emplace(surface.GetKey(), context).second;
    }
    if (!contextInserted) {
        DestroySwapchainResources(*context);
        vkDestroySurfaceKHR(m_instance, context->surface, nullptr);
        context->surface = VK_NULL_HANDLE;
        context->nativeWindowLifetimeToken.reset();
        return false;
    }
    if (!m_surfaceCreationGate.MarkCreated(surface.nativeWindowHandle, generation)) {
        NeoWPF::Diagnostics::Catastrophic(
            "[Vulkan] Native-window surface gate lost a pending generation");
        {
            std::lock_guard<std::mutex> lock(m_windowContextsMutex);
            const auto iterator = m_windowContexts.find(surface.GetKey());
            if (iterator != m_windowContexts.end() && iterator->second == context) {
                m_windowContexts.erase(iterator);
            }
        }
        DestroySwapchainResources(*context);
        vkDestroySurfaceKHR(m_instance, context->surface, nullptr);
        context->surface = VK_NULL_HANDLE;
        context->nativeWindowLifetimeToken.reset();
        return false;
    }
    creationStateGuard.completed = true;
    return true;
}

NeoWPF::Result<void> VulkanRendering::DestroySurface(
    const NeoWPF::Rendering::RenderSurface& surface)
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    if (!surface.nativeWindowHandle || !surface.generation) {
        return NeoWPF::Fail<std::string>{
            "Vulkan surface destruction requires a valid generation"};
    }

    std::lock_guard<std::mutex> contextLock(m_windowContextsMutex);
    const auto iterator = m_windowContexts.find(surface.GetKey());
    if (iterator == m_windowContexts.end()) {
        return NeoWPF::Fail<std::string>{
            "Vulkan renderer has no context for the requested surface generation"};
    }
    if (m_surfaceCreationGate.GetState(
            surface.nativeWindowHandle, surface.GetGenerationId()) !=
        SurfaceGate::State::Created) {
        return NeoWPF::Fail<std::string>{
            "Vulkan native-window gate has no created state for the requested generation"};
    }

    const auto& context = iterator->second;
    if (m_device == VK_NULL_HANDLE || m_instance == VK_NULL_HANDLE ||
        context->surface == VK_NULL_HANDLE) {
        return NeoWPF::Fail<std::string>{
            "Vulkan surface context has incomplete device or surface ownership"};
    }

    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Vulkan/Surface] destroying context: handle=%p generation=%llu extent=%ux%u imageCount=%zu framebufferCount=%zu",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()),
        context->swapchainExtent.width, context->swapchainExtent.height,
        context->swapchainImages.size(), context->framebuffers.size());

    const VkResult idleResult = vkDeviceWaitIdle(m_device);
    if (idleResult != VK_SUCCESS && idleResult != VK_ERROR_DEVICE_LOST) {
        return NeoWPF::Fail<std::string>{
            std::string("Vulkan device did not become idle before surface destruction: ") +
            VkResultName(idleResult)};
    }

    DestroySwapchainResources(*context);
    vkDestroySurfaceKHR(m_instance, context->surface, nullptr);
    context->surface = VK_NULL_HANDLE;
    context->nativeWindowLifetimeToken.reset();
    m_windowContexts.erase(iterator);
    if (!m_surfaceCreationGate.MarkNotCreated(
            surface.nativeWindowHandle, surface.GetGenerationId())) {
        NeoWPF::Diagnostics::Catastrophic(
            "[Vulkan] Native-window surface gate lost a created generation during destruction");
    }
    return NeoWPF::Success<void>{};
}

NeoWPF::Result<void> VulkanRendering::ShutdownDevice()
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    std::lock_guard<std::mutex> contextLock(m_windowContextsMutex);
    if (!m_windowContexts.empty()) {
        return NeoWPF::Fail<std::string>{
            "Vulkan device shutdown rejected while surface contexts remain"};
    }

    if (m_device != VK_NULL_HANDLE) {
        const VkResult idleResult = vkDeviceWaitIdle(m_device);
        if (idleResult != VK_SUCCESS && idleResult != VK_ERROR_DEVICE_LOST) {
            return NeoWPF::Fail<std::string>{
                std::string("Vulkan device did not become idle before shutdown: ") +
                VkResultName(idleResult)};
        }
    }

    DestroyTextureResources();
    if (m_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_device, nullptr);
        m_device = VK_NULL_HANDLE;
    }
    if (m_instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
    }
    m_physicalDevice = VK_NULL_HANDLE;
    m_initialized = false;
    return NeoWPF::Success<void>{};
}

bool VulkanRendering::IsInitialized() const noexcept { return m_initialized; }

void VulkanRendering::Resize(const NeoWPF::Rendering::RenderSurface& surface,
                             unsigned int width, unsigned int height) noexcept
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    auto* context = FindWindowContext(surface.GetKey());
    if (m_initialized && context && width > 0 && height > 0 &&
        (context->swapchainExtent.width != width || context->swapchainExtent.height != height)) {
        if (m_device == VK_NULL_HANDLE) {
            NeoWPF::Diagnostics::Catastrophic(
                "[Vulkan] Resize rejected because the device is unavailable");
            context->frameActive = false;
            context->swapchainExtent = {};
            return;
        }

        const VkResult idleResult = vkDeviceWaitIdle(m_device);
        if (idleResult != VK_SUCCESS) {
            NeoWPF::Diagnostics::Catastrophic(
                "[Vulkan] Resize could not idle the device: %s (%d)",
                VkResultName(idleResult), static_cast<int>(idleResult));
            context->frameActive = false;
            context->swapchainExtent = {};
            return;
        }

        if (!CreateSwapchainResources(*context, width, height)) {
            NeoWPF::Diagnostics::Catastrophic("[Vulkan] Resize failed: swapchain resources are unavailable");
            context->swapchainExtent = {};
            context->frameActive = false;
        }
    }
}

void VulkanRendering::BeginFrame(const NeoWPF::Rendering::RenderSurface& surface)
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    auto* context = FindWindowContext(surface.GetKey());
    if (!m_initialized || !context || context->swapchainExtent.width == 0 || context->swapchainExtent.height == 0) {
        return;
    }
    if (context->inFlight == VK_NULL_HANDLE) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan] BeginFrame skipped because the window fence is unavailable");
        return;
    }
    VkResult result = vkWaitForFences(m_device, 1, &context->inFlight, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        context->frameActive = false;
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan] vkWaitForFences failed: %s (%d)",
            VkResultName(result), static_cast<int>(result));
        return;
    }
    result = vkAcquireNextImageKHR(
        m_device, context->swapchain, UINT64_MAX, context->imageAvailable, VK_NULL_HANDLE, &context->currentImage);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Info,
            "[Vulkan/Frame] acquire failed: handle=%p generation=%llu result=%s (%d)",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()),
            VkResultName(result), static_cast<int>(result));
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            RecreateSwapchain(surface, *context);
        }
        return;
    }
    if (result == VK_SUBOPTIMAL_KHR) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Info,
            "[Vulkan] vkAcquireNextImageKHR returned VK_SUBOPTIMAL_KHR");
    }
    result = vkResetCommandBuffer(context->commandBuffers[context->currentImage], 0);
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan] vkResetCommandBuffer failed: %s (%d)",
            VkResultName(result), static_cast<int>(result));
        RecreateSwapchain(surface, *context);
        return;
    }
    const VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
    result = vkBeginCommandBuffer(context->commandBuffers[context->currentImage], &beginInfo);
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan] vkBeginCommandBuffer failed: %s (%d)",
            VkResultName(result), static_cast<int>(result));
        RecreateSwapchain(surface, *context);
        return;
    }
    const VkClearValue clearValue{{0.0f, 0.0f, 0.0f, 1.0f}};
    const VkRenderPassBeginInfo renderPassInfo{
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, context->renderPass,
        context->framebuffers[context->currentImage], {{0, 0}, context->swapchainExtent}, 1, &clearValue};
    vkCmdBeginRenderPass(context->commandBuffers[context->currentImage], &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
    context->frameActive = true;
}

void VulkanRendering::Present(const NeoWPF::Rendering::RenderSurface& surface)
{
    std::lock_guard<std::recursive_mutex> renderLock(m_renderMutex);
    auto* context = FindWindowContext(surface.GetKey());
    if (!context || !context->frameActive) {
        return;
    }
    vkCmdEndRenderPass(context->commandBuffers[context->currentImage]);
    VkResult result = vkEndCommandBuffer(context->commandBuffers[context->currentImage]);
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan] vkEndCommandBuffer failed: %s (%d)",
            VkResultName(result), static_cast<int>(result));
        RecreateSwapchain(surface, *context);
        return;
    }
    result = vkResetFences(m_device, 1, &context->inFlight);
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan] Could not reset the window fence: %s (%d)",
            VkResultName(result), static_cast<int>(result));
        RecreateSwapchain(surface, *context);
        return;
    }
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkSubmitInfo submitInfo{
        VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 1, &context->imageAvailable, &waitStage,
        1, &context->commandBuffers[context->currentImage], 1, &context->renderFinished};
    result = vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, context->inFlight);
    if (result != VK_SUCCESS) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Debug,
            "[Vulkan/Frame] submit failed: handle=%p generation=%llu image=%u result=%s (%d)",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()), context->currentImage,
            VkResultName(result), static_cast<int>(result));
        RecreateSwapchain(surface, *context);
        return;
    }
    const VkPresentInfoKHR presentInfo{
        VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &context->renderFinished,
        1, &context->swapchain, &context->currentImage, nullptr};
    result = vkQueuePresentKHR(m_presentQueue, &presentInfo);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Info,
            "[Vulkan/Frame] present failed: handle=%p generation=%llu image=%u result=%s (%d)",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()), context->currentImage,
            VkResultName(result), static_cast<int>(result));
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            RecreateSwapchain(surface, *context);
            return;
        }
    } else if (result == VK_SUBOPTIMAL_KHR) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Info,
            "[Vulkan] vkQueuePresentKHR returned VK_SUBOPTIMAL_KHR");
    }
    if (!context->hasPresentedFrame && (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)) {
        context->hasPresentedFrame = true;
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Info,
            "[Vulkan/Frame] first present: handle=%p generation=%llu image=%u result=%s",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()), context->currentImage,
            VkResultName(result));
    }
    context->frameActive = false;
}

}

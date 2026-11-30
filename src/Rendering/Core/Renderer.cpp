#include <NeoWPF/Platform/PlatformRegistry.h>
#include <NeoWPF/Rendering/Renderer.h>
#include <NeoWPF/Diagnostics/Logger.h>

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <unordered_map>

namespace {

struct WindowFrameState {
    std::uint64_t lastCommandHash = 0;
    double lastScaleFactor = 1.0;
    bool hasCommandHash = false;
    unsigned int lastWidth = 0;
    unsigned int lastHeight = 0;
    bool hasSize = false;
    bool framePending = false;
    bool frameSubmitted = false;
    bool surfaceCreated = false;
};

std::unordered_map<NeoWPF::Rendering::RenderSurfaceKey,
                   WindowFrameState,
                   NeoWPF::Rendering::RenderSurfaceKeyHash> s_windowStates;

WindowFrameState& GetWindowFrameState(
    const NeoWPF::Rendering::RenderSurface& surface)
{
    return s_windowStates[surface.GetKey()];
}

WindowFrameState* FindWindowFrameState(const NeoWPF::Rendering::RenderSurface& surface) noexcept
{
    if (!surface.IsValid()) {
        return nullptr;
    }
    const auto state = s_windowStates.find(surface.GetKey());
    if (state == s_windowStates.end()) {
        return nullptr;
    }
    return &state->second;
}

void HashBytes(std::uint64_t& hash, const void* value, std::size_t size) noexcept
{
    constexpr std::uint64_t prime = 1099511628211ull;
    const auto* bytes = static_cast<const std::byte*>(value);
    for (std::size_t index = 0; index < size; ++index) {
        hash ^= static_cast<std::uint8_t>(bytes[index]);
        hash *= prime;
    }
}

template <typename T>
void HashValue(std::uint64_t& hash, const T& value) noexcept
{
    HashBytes(hash, &value, sizeof(value));
}

void HashValue(std::uint64_t& hash, bool value) noexcept
{
    const std::uint8_t normalized = value ? 1u : 0u;
    HashValue(hash, normalized);
}

void HashClip(std::uint64_t& hash, const NeoWPF::Rendering::ClipRect& clip) noexcept
{
    HashValue(hash, clip.x);
    HashValue(hash, clip.y);
    HashValue(hash, clip.w);
    HashValue(hash, clip.h);
    HashValue(hash, clip.active);
}

void HashPaint(std::uint64_t& hash, const NeoWPF::Rendering::Paint& paint) noexcept
{
    HashValue(hash, paint.kind);
    HashValue(hash, paint.color);
    HashValue(hash, paint.gradientIndex);
}

std::uint64_t HashCommandList(const NeoWPF::Rendering::CommandList& commands) noexcept
{
    using CommandList = NeoWPF::Rendering::CommandList;
    constexpr std::uint64_t offset = 14695981039346656037ull;
    std::uint64_t hash = offset;
    HashValue(hash, commands.commands.size());

    for (const auto& command : commands.commands) {
        const auto kind = command.GetKind();
        HashValue(hash, kind);
        switch (kind) {
        case CommandList::CommandKind::Rect: {
            const auto& rect = command.GetRect();
            HashValue(hash, rect.x);
            HashValue(hash, rect.y);
            HashValue(hash, rect.w);
            HashValue(hash, rect.h);
            HashPaint(hash, rect.paint);
            HashValue(hash, rect.opacity);
            HashClip(hash, rect.clip);
            HashValue(hash, rect.rotationRadians);
            HashValue(hash, rect.pivotX);
            HashValue(hash, rect.pivotY);
            break;
        }
        case CommandList::CommandKind::RoundedRect: {
            const auto& rect = command.GetRoundedRect();
            HashValue(hash, rect.x);
            HashValue(hash, rect.y);
            HashValue(hash, rect.w);
            HashValue(hash, rect.h);
            HashValue(hash, rect.topLeft);
            HashValue(hash, rect.topRight);
            HashValue(hash, rect.bottomRight);
            HashValue(hash, rect.bottomLeft);
            HashPaint(hash, rect.paint);
            HashValue(hash, rect.opacity);
            HashClip(hash, rect.clip);
            HashValue(hash, rect.rotationRadians);
            HashValue(hash, rect.pivotX);
            HashValue(hash, rect.pivotY);
            break;
        }
        case CommandList::CommandKind::Arc: {
            const auto& arc = command.GetArc();
            HashValue(hash, arc.centerX);
            HashValue(hash, arc.centerY);
            HashValue(hash, arc.radius);
            HashValue(hash, arc.thickness);
            HashValue(hash, arc.startAngleRadians);
            HashValue(hash, arc.sweepAngleRadians);
            HashPaint(hash, arc.paint);
            HashValue(hash, arc.opacity);
            HashClip(hash, arc.clip);
            break;
        }
        case CommandList::CommandKind::TexturedQuad: {
            const auto& quad = command.GetTexturedQuad();
            HashValue(hash, quad.x);
            HashValue(hash, quad.y);
            HashValue(hash, quad.w);
            HashValue(hash, quad.h);
            HashValue(hash, quad.u0);
            HashValue(hash, quad.v0);
            HashValue(hash, quad.u1);
            HashValue(hash, quad.v1);
            HashValue(hash, quad.textureId);
            HashPaint(hash, quad.tint);
            HashValue(hash, quad.opacity);
            HashClip(hash, quad.clip);
            HashValue(hash, quad.rotationRadians);
            HashValue(hash, quad.pivotX);
            HashValue(hash, quad.pivotY);
            break;
        }
        }
    }

    HashValue(hash, commands.clearColor);
    HashValue(hash, commands.hasClearColor);
    HashValue(hash, commands.gradients.size());
    for (const auto& gradient : commands.gradients) {
        HashValue(hash, gradient.kind);
        HashValue(hash, gradient.spread);
        for (const auto value : gradient.mapping) {
            HashValue(hash, value);
        }
        HashValue(hash, gradient.focalX);
        HashValue(hash, gradient.focalY);
        HashValue(hash, gradient.opacity);
        HashValue(hash, gradient.stopOffset);
        HashValue(hash, gradient.stopCount);
    }
    HashValue(hash, commands.gradientStops.size());
    for (const auto& stop : commands.gradientStops) {
        HashValue(hash, stop.offset);
        HashValue(hash, stop.color);
    }
    return hash;
}

NeoWPF::Contracts::IRendering* CurrentRendering() noexcept
{
    auto* platform = NeoWPF::Platform::CurrentPlatform();
    return platform ? &platform->Rendering() : nullptr;
}

}

std::uint64_t NeoWPF::Rendering::CommandList::ComputeHash() const noexcept
{
    return HashCommandList(*this);
}

bool NeoWPF::Rendering::Renderer_Initialize(const RenderSurface& surface)
{
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Renderer/Surface] initialize request: handle=%p generation=%llu valid=%d",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()), surface.IsValid() ? 1 : 0);
    auto surfaceUse = surface.TryAcquireUse();
    if (!surfaceUse.owns_lock()) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Renderer/Surface] initialize rejected: handle=%p generation=%llu surface became unavailable",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()));
        return false;
    }
    auto& state = GetWindowFrameState(surface);
    if (state.surfaceCreated) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Renderer/Surface] already initialized: handle=%p generation=%llu",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()));
        return true;
    }
    auto* rendering = CurrentRendering();
    if (!rendering) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Renderer/Surface] initialize failed: handle=%p generation=%llu no rendering backend",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()));
        return false;
    }
    if (!rendering->IsInitialized() && !rendering->InitializeDevice(surface)) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Renderer/Surface] device initialization failed: handle=%p generation=%llu",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()));
        return false;
    }
    state.surfaceCreated = rendering->CreateSurface(surface);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Renderer/Surface] backend create result=%s: handle=%p generation=%llu backendInitialized=%d",
        state.surfaceCreated ? "complete" : "failed", surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()), rendering->IsInitialized() ? 1 : 0);
    return state.surfaceCreated;
}

void NeoWPF::Rendering::Renderer_DestroySurface(const RenderSurface& surface)
{
    if (!surface.nativeWindowHandle || !surface.generation) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Renderer/Surface] destroy ignored: handle=%p generation=%llu generationObject=%d",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()), surface.generation ? 1 : 0);
        return;
    }
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Renderer/Surface] destroy request: handle=%p generation=%llu valid=%d",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()), surface.IsValid() ? 1 : 0);
    auto surfaceDestruction = surface.LockForDestruction();
    if (!surfaceDestruction.owns_lock()) {
        return;
    }
    const auto state = s_windowStates.find(surface.GetKey());
    if (state == s_windowStates.end()) {
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
            NeoWPF::Diagnostics::Level::Trace,
            "[Renderer/Surface] destroy found no matching state: handle=%p generation=%llu stateFound=%d",
            surface.nativeWindowHandle,
            static_cast<unsigned long long>(surface.GetGenerationId()),
            state != s_windowStates.end() ? 1 : 0);
        return;
    }
    if (state->second.surfaceCreated) {
        if (auto* rendering = CurrentRendering()) {
            rendering->DestroySurface(surface);
        }
    }
    s_windowStates.erase(state);
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Renderer/Surface] destroy completed: handle=%p generation=%llu",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()));
}

void NeoWPF::Rendering::Renderer_Shutdown()
{
    if (auto* rendering = CurrentRendering()) {
        rendering->ShutdownDevice();
    }
    s_windowStates.clear();
}

void NeoWPF::Rendering::Renderer_Resize(const RenderSurface& surface, unsigned int w, unsigned int h)
{
    auto surfaceUse = surface.TryAcquireUse();
    if (!surfaceUse.owns_lock()) {
        return;
    }
    auto* state = FindWindowFrameState(surface);
    if (!state) {
        return;
    }

    if (state->hasSize && w == state->lastWidth && h == state->lastHeight) {
        return;
    }
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Renderer,
        NeoWPF::Diagnostics::Level::Trace,
        "[Renderer/Surface] resize request: handle=%p generation=%llu previousExtent=%ux%u extent=%ux%u",
        surface.nativeWindowHandle,
        static_cast<unsigned long long>(surface.GetGenerationId()),
        state->hasSize ? state->lastWidth : 0u, state->hasSize ? state->lastHeight : 0u, w, h);
    state->hasCommandHash = false;
    state->lastWidth = w;
    state->lastHeight = h;
    state->hasSize = true;
    if (auto* rendering = CurrentRendering()) {
        rendering->Resize(surface, w, h);
    }
}

void NeoWPF::Rendering::Renderer_BeginFrame(const RenderSurface& surface)
{
    auto surfaceUse = surface.TryAcquireUse();
    if (!surfaceUse.owns_lock()) {
        return;
    }
    auto* state = FindWindowFrameState(surface);
    if (!state) {
        return;
    }

    state->framePending = true;
    state->frameSubmitted = false;
}

void NeoWPF::Rendering::Renderer_Execute(
    const RenderSurface& surface, const CommandList& cmd, double scaleFactor)
{
    if (!std::isfinite(scaleFactor) || scaleFactor <= 0.0) {
        NeoWPF::Diagnostics::Catastrophic(
            "Render commands rejected because the window scale is invalid");
        return;
    }

    auto surfaceUse = surface.TryAcquireUse();
    if (!surfaceUse.owns_lock()) {
        return;
    }
    auto* state = FindWindowFrameState(surface);
    if (!state) {
        return;
    }

    if (!state->framePending) {
        return;
    }
    const auto commandHash = cmd.ComputeHash();
    if (state->hasCommandHash && commandHash == state->lastCommandHash &&
        scaleFactor == state->lastScaleFactor) {
        state->framePending = false;
        return;
    }
    if (auto* rendering = CurrentRendering()) {
        rendering->PrepareGradientAtlas(cmd);
        rendering->BeginFrame(surface);
        rendering->Execute(surface, cmd, scaleFactor);
        state->lastCommandHash = commandHash;
        state->lastScaleFactor = scaleFactor;
        state->hasCommandHash = true;
        state->frameSubmitted = true;
    }
    state->framePending = false;
}

void NeoWPF::Rendering::Renderer_Present(const RenderSurface& surface)
{
    auto surfaceUse = surface.TryAcquireUse();
    if (!surfaceUse.owns_lock()) {
        return;
    }
    auto* state = FindWindowFrameState(surface);
    if (!state) {
        return;
    }

    if (state->frameSubmitted) {
        if (auto* rendering = CurrentRendering()) {
            rendering->Present(surface);
        }
    }
    state->frameSubmitted = false;
}

uint32_t NeoWPF::Rendering::Renderer_CreateTexture(unsigned int w, unsigned int h, const void* rgbaData)
{
    if (auto* rendering = CurrentRendering()) {
        const auto textureId = rendering->CreateTexture(w, h, rgbaData);
        NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::TextRendering,
            NeoWPF::Diagnostics::Level::Debug,
            "[Renderer] CreateTexture size=%ux%u data=%p textureId=%u initialized=%d",
            w, h, rgbaData, textureId, rendering->IsInitialized() ? 1 : 0);
        return textureId;
    }
    NeoWPF::Diagnostics::Catastrophic("[Renderer] CreateTexture no active rendering backend size=%ux%u", w, h);
    return 0;
}

void NeoWPF::Rendering::Renderer_DestroyTexture(uint32_t id)
{
    if (auto* rendering = CurrentRendering()) {
        rendering->DestroyTexture(id);
    }
}

void NeoWPF::Rendering::Renderer_ClearTextures()
{
    if (auto* rendering = CurrentRendering()) {
        rendering->ClearTextures();
    }
}

bool NeoWPF::Rendering::Renderer_IsInitialized()
{
    auto* rendering = CurrentRendering();
    return rendering && rendering->IsInitialized();
}

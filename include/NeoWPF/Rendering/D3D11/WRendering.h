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

#include <NeoWPF/Contracts/IRendering.h>

namespace NeoWPF::Rendering::D3D11 {

class WRendering final : public NeoWPF::Contracts::IRendering {
public:
    bool InitializeDevice(const NeoWPF::Rendering::RenderSurface& surface) override;
    bool CreateSurface(const NeoWPF::Rendering::RenderSurface& surface) override;
    NeoWPF::Result<void> DestroySurface(
        const NeoWPF::Rendering::RenderSurface& surface) override;
    NeoWPF::Result<void> ShutdownDevice() override;
    bool IsInitialized() const noexcept override;
    void Resize(const NeoWPF::Rendering::RenderSurface& surface,
                unsigned int width, unsigned int height) noexcept override;
    void BeginFrame(const NeoWPF::Rendering::RenderSurface& surface) override;
    void Execute(const NeoWPF::Rendering::RenderSurface& surface,
                 const NeoWPF::Rendering::CommandList& commands,
                 double scaleFactor) override;
    void Present(const NeoWPF::Rendering::RenderSurface& surface) override;
    std::uint32_t CreateTexture(unsigned int width, unsigned int height, const void* rgbaData) override;
    void DestroyTexture(std::uint32_t id) noexcept override;
    void ClearTextures() noexcept override;
};

}

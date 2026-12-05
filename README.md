## NeoWPF — A Modern C++ UI Framework

**Great apps start with you.**

[![License](https://img.shields.io/badge/license-Apache%202.0-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20Android-lightgrey)](Compile.md)
[![C++](https://img.shields.io/badge/C%2B%2B-20-blue)](Compile.md)
[![Docs](https://img.shields.io/badge/docs-website-informational)](https://neowpf.github.io/Docs/)
[![Docs Source](https://img.shields.io/badge/docs-source-lightgrey)](https://github.com/NeoWPF/Docs)

### Design Goals
There's a myriad of frameworks out there, and each may have their own reason to exist. NeoWPF has these design goals:

- Familiar : bring the WPF development model to native C++, including XAML, dependency properties, resources, and data binding

- Native : built around C++ from the ground up, rather than wrapping another UI framework

- Cross-platform : support multiple operating systems while keeping application code largely platform independent.

### Platform Support

| Platform | Status | Notes |
|---|---|---|
| Windows | ✅ Most mature | Primary development target |
| Linux   | ✅ Mature | Primary development target |
| Android | 🟡 Partial | Under active development |

### Quick Start
```cpp
#include <NeoWPF/NeoWPF.h>

/* @note
/  NeoWPF.h includes all of the stuff you need, do not include internal header files.
*/

int Core::Entry(const Core::LaunchContext&)
{
    using namespace NeoWPF;

    Application::Initialize();

    auto& app = Application::Current();
    auto window = app.CreateWindow(L"NeoWPF", 800, 600);

    Ref<Grid> root = New<Grid>();
    root->SetBackgroundBrush(New<SolidBrush>(0xFF1E1E1Eu));

    Ref<StackPanel> panel = New<StackPanel>();
    panel->SetSpacing(16);
    panel->SetHorizontalAlignment(HorizontalAlignment::Center);
    panel->SetVerticalAlignment(VerticalAlignment::Center);

    Ref<TextBlock> title = New<TextBlock>(L"Hello, NeoWPF");
    title->SetFontSize(32);
    title->SetForeground(New<SolidBrush>(0xFFFFFFFFu));
    panel->AddChild(title);

    Ref<Button> button = New<Button>(L"Click me");
    button->SetWidth(200);
    button->SetHeight(45);
    button->SetBackgroundBrush(New<SolidBrush>(0xFF4F86C6u));
    button->Click += []() {
        // click logic
    };
    panel->AddChild(button);

    root->AddChild(panel);
    window.SetContent(root);

    auto result = Application::Run();
    Application::Shutdown();
    return result;
}
```

For XAML and better usage of NeoWPF, NeoPM is required which also gives support for XAML, project management, resources and much more.

### History

NeoWPF started off as one small project because I wanted WPF but made in a native and modern language, like C++.

At first it was small and locked to Windows, but as time went on I kept working more and more on NeoWPF and got it to where it's now.

I started off as only one developer working on the entire project, but as time passed I eventually got a bit of help from my friends and the community as well.

### Vision

I believe NeoWPF has a lot of potential to become widely used across its supported platforms.

With more developers contributing to the project, I see NeoWPF eventually being able to live alongside WPF and Qt without becoming bloated.

### Features

NeoWPF implements the WPF development model natively in C++: XAML, dependency properties, data binding, triggers, and Visual State Manager.

* Visual tree is thread-safe, and custom window chrome is built in

* XAML is compiled at build time by NeoCM rather than parsed at runtime

* NeoPM handles project setup, resources, and builds

* Controls cover Button, TextBox, ComboBox, ListBox, Image, ScrollViewer, and Popup, with Grid, Panel, and Border for layout

* Localization, animation, routed input events, and video and audio playback are included

Full control listings are in UI/Controls and UI/Layout; the remaining subsystems are under UI/, Renderer/, and Platform/.

### Documentation

API index and full documentation: **https://neowpf.github.io/Docs/**

Source files: [NeoWPF/Docs](https://github.com/NeoWPF/Docs).

### Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for the project's contribution and ownership notice.

### Notice

NeoWPF is an independent project. It is not made, endorsed, sponsored, or affiliated with Microsoft Corporation or any of its subsidiaries. Microsoft, Windows, WPF, and all other Microsoft names and marks are trademarks of Microsoft Corporation or its affiliates. NeoWPF is not supported or guaranteed by Microsoft.

### License

NeoWPF uses the Apache 2.0 license, See [LICENSE](./LICENSE) for details.
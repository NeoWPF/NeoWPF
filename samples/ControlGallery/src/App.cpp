#include <NeoWPF/NeoWPF.h>
#include <Gallery/MainWindow.h>

int NeoWPF::Core::Entry(const NeoWPF::Core::LaunchContext&)
{
    NeoWPF::Core::Application::Initialize();
    NeoWPF::Diagnostics::InitializeCrashHandler();

    auto windowHost = Gallery::CreateMainWindow();
    NeoWPF::Core::Application::Current().CreateWindow(windowHost, 720, 420);

    const auto result = NeoWPF::Core::Application::Run();
    NeoWPF::Diagnostics::ShutdownCrashHandler();
    return result;
}

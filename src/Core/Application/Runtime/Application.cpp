#include <NeoWPF/Core/Application/Application.h>
#include <NeoWPF/Core/Application/ApplicationInternal.h>
#include <NeoWPF/Core/Application/ApplicationTheme.h>
#include <NeoWPF/Diagnostics/DeveloperWarnings.h>
#include <NeoWPF/UI/Controls/Window.h>
#include <NeoWPF/UI/Properties/Registration/DependencyPropertyRegistration.h>
#include <NeoWPF/UI/Markup/Xaml/Parsing/XamlMarkupExtension.h>
#include <NeoWPF/UI/Markup/Xaml/Runtime/XamlTypeRegistry.h>
#include <NeoWPF/UI/Animation/AnimationController.h>
#include <NeoWPF/Diagnostics/CrashHandler.h>
#include <NeoWPF/Diagnostics/Logger.h>
#include <NeoWPF/Diagnostics/PerformanceMetrics.h>
#include <NeoWPF/Platform/PlatformRegistry.h>
#include <NeoWPF/Core/Threading/ThreadAffinity.h>
#include <NeoWPF/UI/Localization/LocalizationManager.h>

#include <NeoWPFBuildInfo.h>

#include <atomic>
#include <exception>
#include <mutex>

namespace NeoWPF::Core {

namespace {

std::atomic<bool> s_initialized{false};
std::atomic<bool> s_shutdown{false};

}

std::shared_ptr<Application> Application::s_current = nullptr;

void Application::AddLocale(std::shared_ptr<NeoWPF::UI::Localization::LocaleTable> table)
{
    if (!table || !table->IsValid()) {
        return;
    }
    if (NeoWPF::UI::Localization::LocalizationManager::Get().ReplaceTable(*table)) {
        m_locales.push_back(std::move(table));
    }
}

void Application::Initialize()
{
    NeoWPF::UI::ResetAnimations();
    s_shutdown.store(false, std::memory_order_release);
    NEO_WPF_STARTUP_ACTION("Application.Initialize");
    NeoWPF::Core::Threading::ThreadAffinity::RegisterMainThread();
    NeoWPF::Diagnostics::Log(
        NeoWPF::Diagnostics::Category::Application,
        NeoWPF::Diagnostics::Level::Info,
        "NeoWPF\nVersion: %s\nBuilt at: %s\nConfiguration: %s",
        NEOWPF_VERSION_STRING,
        NEOWPF_BUILD_TIME,
        NEOWPF_BUILD_CONFIGURATION);
    if (!NeoWPF::Platform::HasPlatform()) {
        NeoWPF::Platform::RegisterPlatform(NeoWPF::Platform::CreateDefaultPlatform());
    }
    if (!NeoWPF::Platform::HasPlatform()) {
        NeoWPF::Platform::ExitForMissingPlatform();
    }
    NeoWPF::Diagnostics::InitializeCrashHandler();
    NeoWPF::Core::ApplicationResources::Resources::Initialize();
    auto& themeManager = NeoWPF::Core::ApplicationThemes::ThemeManager::Instance();
    themeManager.RegisterBuiltInThemes();
    themeManager.SetActiveTheme("Light Mint");
    NeoWPF::Diagnostics::PerformanceMetrics::Initialize();
#if defined(_DEBUG)
    ShowConsole(true);
#else
    ShowConsole(false);
#endif
    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application, NeoWPF::Diagnostics::Level::Info, "Application::Initialize begin");
    if (!s_current) {
        s_current = std::make_shared<Application>();
    }
    auto& appState = GetAppState();
    appState.applicationSession.Begin();
    {
        std::lock_guard<std::mutex> lock(appState.windowSessionsMutex);
        appState.hasCreatedWindow = false;
    }
    appState.mainThreadExecutor = std::make_unique<NeoWPF::Core::Threading::MainThreadExecutor>();
    appState.backgroundExecutor = std::make_unique<NeoWPF::Core::Threading::BackgroundExecutor>();
    NeoWPF::UI::Properties::RegisterCoreControlProperties();
    NeoWPF::UI::Markup::Xaml::ValidateXamlRegistrations();
    NeoWPF::UI::Markup::Xaml::RegisterXamlMarkupExtensions();
    const bool wasInitialized = s_initialized.exchange(true, std::memory_order_acq_rel);

    NeoWPF::Diagnostics::Log(NeoWPF::Diagnostics::Category::Application, NeoWPF::Diagnostics::Level::Info, "Application::Initialize complete");
    if (!wasInitialized && s_current) {
        s_current->InitializeOnLoad();
    }
}

NeoWPF::Platform::Window Application::CreateWindow(const wchar_t* title, int width, int height)
{
    return CreateWindow(title, width, height, nullptr);
}

NeoWPF::Platform::Window Application::CreateWindow(
    const wchar_t* title,
    int width,
    int height,
    const std::shared_ptr<NeoWPF::UI::Window>& windowHost)
{
    if (!s_initialized.load(std::memory_order_acquire)) {
        NeoWPF::Platform::ExitForUninitializedApplication();
    }
    if (!title) {
        return NeoWPF::Platform::Window();
    }
    auto* platform = NeoWPF::Platform::CurrentPlatform();
    if (!platform) {
        return NeoWPF::Platform::Window();
    }

    auto& appState = GetAppState();
    std::lock_guard<std::mutex> creationLock(appState.windowCreationMutex);
    bool isPrimaryWindow = false;
    {
        std::lock_guard<std::mutex> lock(appState.windowSessionsMutex);
        isPrimaryWindow = appState.windowSessions.empty();
    }
    auto selectedHost = appState.applicationSession.SelectContentHost(windowHost, isPrimaryWindow);

    NEO_WPF_STARTUP_ACTION("Application.CreateWindow");    NeoWPF::Diagnostics::PerformanceMetrics::RecordWindowCreate();
    void* nativeHandle = platform->Windowing().CreateWindow(title, width, height, std::move(selectedHost));
    return NeoWPF::Platform::Window(nativeHandle);
}

NeoWPF::Platform::Window Application::CreateWindow(
    const std::shared_ptr<NeoWPF::UI::Window>& windowHost,
    int width,
    int height)
{
    if (!windowHost) {
        return NeoWPF::Platform::Window();
    }
    return CreateWindow(windowHost->GetTitle(), width, height, windowHost);
}

void Application::SetMainWindow(const std::shared_ptr<NeoWPF::UI::Window>& window)
{
    if (IsApplyingPropertyValue()) {
        GetAppState().applicationSession.SetContentHost(window);
        return;
    }
    SetValue(MainWindowProperty(), window);
}

const std::shared_ptr<NeoWPF::UI::Window>& Application::GetMainWindow() const noexcept
{
    return GetAppState().applicationSession.GetContentHost();
}

void Application::ShowConsole(bool visible)
{
    NEO_WPF_STARTUP_ACTION("Application.ShowConsole");
    auto& appState = GetAppState();
    if (appState.consoleVisible.load() == visible) {
        return;
    }

    appState.consoleVisible.store(visible);

    if (auto* platform = NeoWPF::Platform::CurrentPlatform()) {
        platform->Windowing().SetConsoleVisible(visible);
    }
}

bool Application::IsConsoleVisible()
{
    if (auto* platform = NeoWPF::Platform::CurrentPlatform()) {
        return platform->Windowing().IsConsoleVisible();
    }
    return GetAppState().consoleVisible.load();
}

int Application::Run(std::chrono::seconds startupTimeout)
{
    auto* platform = NeoWPF::Platform::CurrentPlatform();
    if (!platform) {
        NeoWPF::Platform::ExitForMissingPlatform();
    }
    return platform->RunApplication(startupTimeout);
}

DeviceCategory Application::GetDeviceCategory() const noexcept
{
    auto* platform = NeoWPF::Platform::CurrentPlatform();
    if (!platform) {
        NeoWPF::Platform::ExitForMissingPlatform();
    }
    return platform->GetDeviceCategory();
}

void Application::Shutdown()
{
    if (s_shutdown.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    NeoWPF::UI::ResetAnimations();

    if (s_initialized.load(std::memory_order_acquire) && s_current) {
        try {
            s_current->OnApplicationQuit();
        } catch (const std::exception& exception) {
            NeoWPF::Diagnostics::Catastrophic(
                "Application::OnApplicationQuit threw an exception: %s", exception.what());
        } catch (...) {
            NeoWPF::Diagnostics::Catastrophic(
                "Application::OnApplicationQuit threw an unknown exception");
        }
    }

    auto& appState = GetAppState();
    if (appState.backgroundExecutor) {
        appState.backgroundExecutor->Stop();
        appState.backgroundExecutor.reset();
    }
    if (appState.mainThreadExecutor) {
        appState.mainThreadExecutor->Stop();
        appState.mainThreadExecutor.reset();
    }
    NeoWPF::Core::Threading::ThreadAffinity::ClearMainThread();
    s_initialized.store(false, std::memory_order_release);
    NeoWPF::Core::ApplicationThemes::ThemeManager::Instance().Clear();
    NeoWPF::Core::ApplicationResources::Resources::Shutdown();
    NeoWPF::Diagnostics::PerformanceMetrics::Shutdown();
    ShutdownApp();
    NeoWPF::UI::ResetAnimations();
    s_current.reset();
}

void Application::InitializeOnLoad()
{
}

void Application::OnApplicationQuit()
{
}

void Application::SetResource(const std::string& key, std::any value)
{
    NeoWPF::Core::ApplicationResources::Resources::SetResource(key, std::move(value));
}

bool Application::SetXamlResource(const std::string& key, const std::any& value)
{
    if (key.empty()) {
        return false;
    }
    NeoWPF::Core::ApplicationResources::Resources::SetResource(key, value);
    return true;
}

bool Application::SetImplicitXamlStyle(
    const std::type_index& targetType,
    const std::shared_ptr<NeoWPF::UI::Styling::Style>& style)
{
    if (targetType == std::type_index(typeid(void)) || !style) {
        return false;
    }
    NeoWPF::Core::ApplicationResources::Resources::SetImplicitStyle(targetType, style);
    return true;
}

bool Application::TryFindResource(const std::string& key, std::any& outValue)
{
    return NeoWPF::Core::ApplicationResources::Resources::TryFindResource(key, outValue);
}

bool Application::TryFindXamlResource(const std::string& key, std::any& outValue) const
{
    return NeoWPF::Core::ApplicationResources::Resources::TryFindResource(key, outValue);
}

bool Application::TryFindImplicitStyle(
    const std::type_index& targetType,
    std::shared_ptr<NeoWPF::UI::Styling::Style>& outStyle) const
{
    return NeoWPF::Core::ApplicationResources::Resources::TryFindImplicitStyle(targetType, outStyle);
}

std::any Application::FindResource(const std::string& key)
{
    return NeoWPF::Core::ApplicationResources::Resources::FindResource(key);
}

bool Application::TryGetResource(const std::string& key, std::any& outValue)
{
    return NeoWPF::Core::ApplicationResources::Resources::TryGetResource(key, outValue);
}

NeoWPF::ResourceManager& Application::Resources()
{
    return NeoWPF::ResourceManager::Instance();
}

Application& Application::Current()
{
    if (!s_initialized.load(std::memory_order_acquire)) {
        NeoWPF::Platform::ExitForUninitializedApplication();
    }
    return *s_current;
}

void Application::SetCurrent(std::shared_ptr<Application> application)
{
    s_current = std::move(application);
}

void Application::ShowDeveloperMessage(const std::wstring& title, const std::wstring& message, DeveloperMessageSeverity severity)
{
    NeoWPF::Diagnostics::QueueDeveloperWarning(title, message, severity);
}

void Application::ClearDeveloperMessages()
{
    NeoWPF::Diagnostics::ClearDeveloperWarnings();
}

}


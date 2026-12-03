#include <NeoPM/Core/Daemon/DaemonCommand.h>
#include <NeoPM/Core/Daemon/ProjectRegistry.h>
#include <NeoPM/Core/Commands/SyncResourcesCommand.h>
#include <NeoPM/Core/ToolchainBootstrap.h>
#include <NeoPM/Resources/ResourceManifest.h>
#include <NeoPM/Utils/FileSystem.h>
#include <NeoPM/Utils/Logger.h>
#include <NeoPM/Utils/NamedMutex.h>
#include <NeoPM/Utils/Process.h>
#include <Winux/Winux.h>

#include <chrono>
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace NeoPM::Core::Daemon {
    namespace {
        struct ProjectWatcher {
            RegisteredProject project;
            std::unique_ptr<Winux::PolledFileWatcher> watcher;
        };

        std::vector<Resources::XamlResourceEntry> DiscoverXamlFiles(
            const std::filesystem::path& projectRoot) {
            std::vector<Resources::XamlResourceEntry> entries;
            std::error_code error;
            for (std::filesystem::recursive_directory_iterator iterator(
                     projectRoot,
                     std::filesystem::directory_options::skip_permission_denied,
                     error), end;
                 iterator != end && !error;
                 iterator.increment(error)) {
                if (iterator->is_directory(error)) {
                    continue;
                }
                if (!iterator->is_regular_file(error) || iterator->path().extension() != ".xaml") {
                    continue;
                }
                const auto relativePath = std::filesystem::relative(iterator->path(), projectRoot, error);
                if (error) {
                    continue;
                }
                auto key = relativePath;
                key.replace_extension();
                entries.push_back({key.generic_string(), relativePath.generic_string()});
            }
            std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
                return left.path < right.path;
            });
            return entries;
        }

        void SynchronizeXamlManifest(const RegisteredProject& project) {
            auto manifest = Resources::ResourceManifest::Load(project.manifestPath);
            if (!manifest) {
                return;
            }
            const auto discovered = DiscoverXamlFiles(project.projectRoot);
            if (manifest->GetXamlEntries() == discovered) {
                return;
            }
            manifest->SetXamlEntries(discovered);
            if (!manifest->Save(project.manifestPath)) {
                Utils::Logger::Instance().Error(
                    "DaemonCommand",
                    "Failed to update XAML entries in: " + project.manifestPath.string());
            }
        }

        std::filesystem::path Normalize(const std::filesystem::path& path) {
            return path.lexically_normal();
        }

        bool IsSameOrWithin(
            const std::filesystem::path& root,
            const std::filesystem::path& path) {
            if (path == root) {
                return true;
            }

            const auto relative = path.lexically_relative(root);
            return !relative.empty() && !relative.is_absolute() &&
                *relative.begin() != "..";
        }

        bool IsRelevantPath(
            const RegisteredProject& project,
            const std::filesystem::path& path) {
            const auto normalizedPath = Normalize(path);
            return normalizedPath == Normalize(project.manifestPath) ||
                normalizedPath.extension() == ".xaml" ||
                IsSameOrWithin(Normalize(project.assetRoot), normalizedPath);
        }

        bool IsRelevantEvent(
            const RegisteredProject& project,
            const Winux::FileEvent& event) {
            if (event.Kind == Winux::FileEventKind::Overflow) {
                return true;
            }

            if (IsRelevantPath(project, event.Path) ||
                (!event.OldPath.empty() && IsRelevantPath(project, event.OldPath))) {
                return true;
            }

            if (event.IsDirectory.value_or(false)) {
                return true;
            }
            return false;
        }

        void Synchronize(const RegisteredProject& project);

        bool AddProjectWatcher(
            const RegisteredProject& project,
            std::map<std::filesystem::path, ProjectWatcher>& watchers) {
            auto options = Winux::WatchOptions{};
            options.Recursive = true;

            auto result = Winux::Get<Winux::FileSystem>().Watch(
                project.projectRoot,
                options);
            if (result.Failed()) {
                Utils::Logger::Instance().Error(
                    "DaemonCommand",
                    "Failed to watch project directory " + project.projectRoot.string() +
                        ": " + result.Message());
                return false;
            }

            auto watcher = std::move(result).Value();
            const auto coverage = watcher->Coverage();
            if (!coverage.Complete) {
                for (const auto& skipped : coverage.Skipped) {
                    Utils::Logger::Instance().Warning(
                        "DaemonCommand",
                        "Project watcher skipped " + skipped.Path.string() +
                            ": " + skipped.Reason);
                }
            }

            watchers.emplace(
                Normalize(project.projectRoot),
                ProjectWatcher{project, std::move(watcher)});
            Synchronize(project);
            return true;
        }

        void Synchronize(const RegisteredProject& project) {
            auto& logger = Utils::Logger::Instance();
            SynchronizeXamlManifest(project);
            auto command = Commands::SyncResourcesCommand(
                project.manifestPath.string(),
                project.generatedSourcePath.parent_path().string()
            );

            if (command.Execute() != 0) {
                logger.Error(
                    "DaemonCommand",
                    "Resource synchronization failed for: " + project.projectRoot.string()
                );
            }
        }
    }

    DaemonCommand::DaemonCommand(bool background)
        : m_background(background) {
    }

    bool DaemonCommand::StartDetached() {
        auto executablePath = ToolchainBootstrap::GetToolExecutablePath();
        if (!Utils::FileSystem::FileExists(executablePath)) {
            executablePath = Utils::FileSystem::GetExecutablePath().value_or(std::filesystem::path{});
        }

        if (executablePath.empty() || !Utils::FileSystem::FileExists(executablePath)) {
            Utils::Logger::Instance().Error(
                "DaemonCommand",
                "The NeoPM executable could not be resolved for daemon startup"
            );
            return false;
        }

        if (!Utils::Process::StartDetached(executablePath, "daemon --background")) {
            Utils::Logger::Instance().Error("DaemonCommand", "Failed to start the NeoPM daemon process");
            return false;
        }

        Utils::Logger::Instance().Info("DaemonCommand", "NeoPM daemon start requested");
        return true;
    }

    bool DaemonCommand::EnsureRunning() {
        return StartDetached();
    }

    int DaemonCommand::Execute() {
        auto& logger = Utils::Logger::Instance();
        if (!m_background && !StartDetached()) {
            logger.Error("DaemonCommand", "Failed to detach the NeoPM daemon from the current console");
            return 1;
        }
        if (!m_background) {
            return 0;
        }

        Utils::NamedMutex mutex("NeoWPF.NeoPM.Daemon");
        if (!mutex.Acquire()) {
            logger.Info("DaemonCommand", "NeoPM daemon is already running");
            return 0;
        }

        auto projects = ProjectRegistry::Load();
        logger.Info("DaemonCommand", "NeoPM daemon started with " + std::to_string(projects.size()) + " registered project(s)");

        std::map<std::filesystem::path, ProjectWatcher> watchers;
        for (const auto& project : projects) {
            if (!AddProjectWatcher(project, watchers)) {
                return 1;
            }
        }

        while (true) {
            projects = ProjectRegistry::Load();

            std::set<std::filesystem::path> registeredProjects;
            for (const auto& project : projects) {
                const auto root = Normalize(project.projectRoot);
                registeredProjects.emplace(root);

                auto existingWatcher = watchers.find(root);
                if (existingWatcher == watchers.end()) {
                    if (!AddProjectWatcher(project, watchers)) {
                        return 1;
                    }
                }
                else {
                    existingWatcher->second.project = project;
                }
            }

            for (auto watcher = watchers.begin(); watcher != watchers.end();) {
                if (!registeredProjects.contains(watcher->first)) {
                    watcher = watchers.erase(watcher);
                }
                else {
                    ++watcher;
                }
            }

            if (watchers.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }

            bool waitForEvents = true;
            for (auto& [root, projectWatcher] : watchers) {
                auto result = projectWatcher.watcher->Wait(
                    waitForEvents
                        ? std::chrono::milliseconds(500)
                        : std::chrono::milliseconds::zero());
                waitForEvents = false;

                if (result.Failed()) {
                    logger.Error(
                        "DaemonCommand",
                        "Failed while watching project directory " + root.string() +
                            ": " + result.Message());
                    return 1;
                }

                const auto watcherState = projectWatcher.watcher->State();
                if (watcherState == Winux::FileWatcherState::RootLost) {
                    logger.Error(
                        "DaemonCommand",
                        "Project directory was lost while watching: " + root.string());
                    return 1;
                }

                if (watcherState != Winux::FileWatcherState::Active) {
                    logger.Error(
                        "DaemonCommand",
                        "Project watcher stopped unexpectedly: " + root.string());
                    return 1;
                }

                bool changed = false;
                for (const auto& event : result.Value()) {
                    if (event.Kind == Winux::FileEventKind::RootLost) {
                        logger.Error(
                            "DaemonCommand",
                            "Project directory was lost while watching: " + root.string());
                        return 1;
                    }

                    changed = changed || IsRelevantEvent(projectWatcher.project, event);
                }

                if (changed) {
                    Synchronize(projectWatcher.project);
                }
            }
        }

        return 0;
    }

    const char* DaemonCommand::GetName() const {
        return "daemon";
    }

    const char* DaemonCommand::GetDescription() const {
        return "Run the NeoPM resource daemon";
    }
}
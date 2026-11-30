pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "NeoWPFControlGallery"
include(":neowpf-android-host")
project(":neowpf-android-host").projectDir =
    file("../../../android/Gradle/Host")

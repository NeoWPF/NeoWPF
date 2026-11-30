pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }

    plugins {
        id("com.android.application") version "9.3.1"
        id("com.android.library") version "9.3.1"
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "NeoWPFAndroid"
include(":app")
include(":neowpf-android-host")
project(":neowpf-android-host").projectDir =
    file("../../android")
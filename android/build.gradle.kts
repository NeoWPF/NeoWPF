import org.jetbrains.kotlin.gradle.tasks.KotlinCompile

plugins {
    id("com.android.library")
}

android {
    namespace = "com.asterin.neowpf.android"
    compileSdk = 36

    defaultConfig {
        minSdk = 24
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    sourceSets {
        getByName("main") {
            manifest.srcFile("AndroidManifest.xml")
            java.directories.clear()
            java.directories.add("NeoWPF")
            kotlin.directories.clear()
            kotlin.directories.add("NeoWPF")
        }
        getByName("androidTest") {
            java.directories.clear()
            java.directories.add("NeoWPF/Surface.Tests")
            kotlin.directories.clear()
            kotlin.directories.add("NeoWPF/Surface.Tests")
        }
    }
}

tasks.withType<KotlinCompile>().configureEach {
    if (!name.contains("AndroidTest")) {
        exclude("**/Surface.Tests/**")
    }
}

dependencies {
    implementation("androidx.activity:activity:1.13.0")
    androidTestImplementation("androidx.test:core:1.7.0")
    androidTestImplementation("androidx.test.ext:junit:1.3.0")
    androidTestImplementation("androidx.test:runner:1.7.0")
}

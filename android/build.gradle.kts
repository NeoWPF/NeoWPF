plugins {
    id("com.android.library")
}

android {
    namespace = "com.asterin.neowpf.android"
    compileSdk = 36

    defaultConfig {
        minSdk = 24
    }

    sourceSets {
        getByName("main") {
            manifest.srcFile("AndroidManifest.xml")
            java.setSrcDirs(listOf("NeoWPF"))
        }
    }
}

dependencies {
    implementation("androidx.activity:activity:1.13.0")
}

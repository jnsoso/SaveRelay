plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// The version comes from the VERSION file at the top of the project.
val appVersion = rootProject.file("../VERSION").readText().trim()
val appVersionCode = run {
    // 1.2.3-beta.4 -> 1020304, 1.2.3 -> 1020399 (a release sorts after its betas)
    val (main, pre) = (appVersion.split("-", limit = 2) + "").let { it[0] to it[1] }
    val n = main.split(".").map { it.toInt() }
    val base = n[0] * 1_000_000 + n[1] * 10_000 + n[2] * 100
    base + if (pre.isEmpty()) 99 else (Regex("\\d+").find(pre)?.value?.toInt() ?: 0)
}

// Official builds are signed with the same key every time (stored in a GitHub secret),
// so in-app updates install over the old version. Local builds use the debug key.
val releaseKey = System.getenv("SAVERELAY_KEYSTORE")?.let { file(it) }?.takeIf { it.exists() }

android {
    namespace = "app.saverelay"
    compileSdk = 35

    defaultConfig {
        applicationId = "app.saverelay"
        minSdk = 26
        targetSdk = 35
        versionCode = appVersionCode
        versionName = appVersion
    }

    signingConfigs {
        if (releaseKey != null) create("saverelay") {
            storeFile = releaseKey
            storePassword = System.getenv("SAVERELAY_KEYSTORE_PASSWORD") ?: "saverelay"
            keyAlias = "saverelay"
            keyPassword = System.getenv("SAVERELAY_KEYSTORE_PASSWORD") ?: "saverelay"
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.findByName("saverelay") ?: signingConfigs.getByName("debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    buildFeatures { compose = true; aidl = true }
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2024.12.01")
    implementation(composeBom)
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.material:material-icons-extended")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.work:work-runtime-ktx:2.9.1")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.8.7")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    implementation("androidx.documentfile:documentfile:1.0.1")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.9.0")
    // Shizuku: lets SaveRelay reach XenDroid+'s saves in Android/data (blocked for apps on Android 13+)
    implementation("dev.rikka.shizuku:api:13.1.5")
    implementation("dev.rikka.shizuku:provider:13.1.5")
    testImplementation("junit:junit:4.13.2")
}

plugins { alias(libs.plugins.android.application) }

android {
    namespace = "dev.roundgauge.map"
    compileSdk = 36
    defaultConfig {
        applicationId = "dev.roundgauge.map"
        minSdk = 33
        targetSdk = 36
        versionCode = 1
        versionName = "0.1"
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

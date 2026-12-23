plugins {
    id("com.android.application")
}

android {
    namespace = "com.slamcar.btremote"
    compileSdk = 34

    defaultConfig {
        applicationId = "com.slamcar.btremote"
        minSdk = 26
        targetSdk = 34
        versionCode = 1
        versionName = "1.0"
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    testImplementation("junit:junit:4.13.2")
}

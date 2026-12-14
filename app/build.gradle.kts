plugins {
    id("com.android.application")
}

android {
    namespace = "com.lrfp.carrots"
    compileSdk = 36
    buildToolsVersion = "36.0.0"

    defaultConfig {
        applicationId = "com.lrfp.carrots"
        minSdk = 26
        targetSdk = 36
        versionCode = 1000001
        versionName = "1.0.1"
    }

    buildFeatures {
        buildConfig = true
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("debug")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    packaging {
        resources {
            merges += "META-INF/xposed/*"
            excludes += "/META-INF/{AL2.0,LGPL2.1}"
        }
    }

    lint {
        abortOnError = true
        checkReleaseBuilds = false
    }
}

androidComponents {
    onVariants(selector().all()) { variant ->
        val buildTypeSuffix = if (variant.buildType == "debug") "-debug" else ""
        variant.outputs.forEach { output ->
            output.outputFileName.set(
                "com.lrfp.carrots_v${output.versionName.get()}${buildTypeSuffix} (${output.versionCode.get()}).apk"
            )
        }
    }
}

val cleanOutputs by tasks.registering(Delete::class) {
    delete(layout.buildDirectory.dir("outputs"))
    outputs.upToDateWhen { false }
}

tasks.named("preBuild") {
    dependsOn(cleanOutputs)
}

dependencies {
    compileOnly("io.github.libxposed:api:102.0.0")
}

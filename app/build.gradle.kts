import java.io.File

plugins {
    id("com.android.application")
}

android {
    namespace = "com.lrfp.carrots"
    compileSdk = 36
    buildToolsVersion = "36.0.0"
    ndkVersion = "30.0.16248370"

    defaultConfig {
        applicationId = "com.lrfp.carrots"
        minSdk = 26
        targetSdk = 36
        versionCode = 1000003
        versionName = "1.0.3"

        ndk {
            abiFilters += "arm64-v8a"
        }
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
        jniLibs {
            useLegacyPackaging = true
        }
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

abstract class BuildCarrotsNative : DefaultTask() {
    @get:InputFile
    abstract val sourceFile: RegularFileProperty

    @get:Input
    abstract val ndkDirPath: Property<String>

    @get:OutputDirectory
    abstract val outputDirectory: DirectoryProperty

    @TaskAction
    fun compile() {
        val isWindows = System.getProperty("os.name").lowercase().contains("win")
        val hostTag = if (isWindows) "windows-x86_64" else "linux-x86_64"
        val clangName = if (isWindows) {
            "aarch64-linux-android26-clang++.cmd"
        } else {
            "aarch64-linux-android26-clang++"
        }
        val clang = File(ndkDirPath.get(), "toolchains/llvm/prebuilt/$hostTag/bin/$clangName")
        if (!clang.isFile) {
            throw GradleException("NDK compiler not found at: ${clang.absolutePath}")
        }

        val outSo = outputDirectory.file("arm64-v8a/libcarrots_native.so").get().asFile
        outSo.parentFile.mkdirs()

        val cmd = listOf(
            clang.absolutePath,
            "-shared",
            "-fPIC",
            "-std=c++17",
            "-O2",
            "-Wall",
            "-Wextra",
            "-fvisibility=hidden",
            "-ffunction-sections",
            "-fdata-sections",
            "-static-libstdc++",
            "-Wl,--gc-sections",
            "-Wl,-z,max-page-size=16384",
            "-s",
            "-llog",
            "-o",
            outSo.absolutePath,
            sourceFile.get().asFile.absolutePath
        )

        val process = ProcessBuilder(cmd)
            .redirectErrorStream(true)
            .start()
        val output = process.inputStream.bufferedReader().readText()
        val exitCode = process.waitFor()
        if (exitCode != 0) {
            throw GradleException("Native compile failed (exit=$exitCode):\n$output")
        }
        if (output.isNotBlank()) {
            logger.lifecycle(output.trim())
        }
    }
}

val buildCarrotsNative by tasks.registering(BuildCarrotsNative::class) {
    sourceFile.set(layout.projectDirectory.file("src/main/jni/carrots_native.cpp"))
    ndkDirPath.set(androidComponents.sdkComponents.ndkDirectory.map { it.asFile.absolutePath })
    outputDirectory.set(layout.buildDirectory.dir("generated/carrotsNativeJniLibs"))
}

androidComponents {
    onVariants(selector().all()) { variant ->
        variant.sources.jniLibs?.addGeneratedSourceDirectory(
            buildCarrotsNative,
            BuildCarrotsNative::outputDirectory
        )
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

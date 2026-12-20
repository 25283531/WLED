import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.google.protobuf)
    alias(libs.plugins.kotlin.serialization)
    alias(libs.plugins.compose.compiler)
    id("kotlin-parcelize")
}

android {
    compileSdk = 37

    defaultConfig {
        applicationId = "ca.cgagnier.wlednativeandroid"
        minSdk = 24
        targetSdk = 37
        versionCode =
            libs.versions.app.versionCode
                .get()
                .toInt()
        versionName =
            libs.versions.app.versionName
                .get()

        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    androidResources {
        localeFilters += listOf("de", "en", "fr", "zh")
        ignoreAssetsPattern =
            "!.svn:!.git:!.ds_store:!*.scc:.*:<dir>_*:!CVS:!thumbs.db:!picasa.ini:!*~:!README.md"
    }

    sourceSets {
        getByName("androidTest").assets.srcDir("$projectDir/schemas")
    }

    buildFeatures {
        buildConfig = true
        compose = true
    }

    dependenciesInfo {
        // Disables dependency metadata when building APKs (for IzzyOnDroid/F-Droid)
        includeInApk = false
    }

    val keystorePath = providers.environmentVariable("ANDROID_KEYSTORE_PATH").orNull
    // 签名材料必须全有或全无：只给路径不给密码/别名会在打包时才以晦涩错误失败，
    // 这里配置阶段直接报错。CI 侧同样校验四个 secret。
    if (!keystorePath.isNullOrBlank()) {
        val missing =
            listOf("ANDROID_KEYSTORE_PASSWORD", "ANDROID_KEY_ALIAS", "ANDROID_KEY_PASSWORD")
                .filter { providers.environmentVariable(it).orNull.isNullOrBlank() }
        require(missing.isEmpty()) { "正式签名配置不完整，缺少环境变量: $missing" }
        require(file(keystorePath).isFile) { "ANDROID_KEYSTORE_PATH 指向的文件不存在: $keystorePath" }
    }
    signingConfigs {
        if (!keystorePath.isNullOrBlank()) {
            create("release") {
                storeFile = file(keystorePath)
                // CI 用 cryptography 生成的 PKCS12（无 keytool），显式声明类型避免按 JKS 解析失败
                storeType = "PKCS12"
                storePassword = providers.environmentVariable("ANDROID_KEYSTORE_PASSWORD").orNull
                keyAlias = providers.environmentVariable("ANDROID_KEY_ALIAS").orNull
                keyPassword = providers.environmentVariable("ANDROID_KEY_PASSWORD").orNull
            }
        }
    }

    buildTypes {
        release {
            // 有正式签名材料就用正式的；没有则回落到 debug keystore。
            // 回落是为了让 CI 产出的 release 包**可以直接安装**——未签名的 APK
            // 在 Android 上连解析都会失败（"解析软件包时出现问题"）。
            // 上架应用商店前必须换成正式 keystore，否则无法覆盖升级。
            signingConfig =
                if (!keystorePath.isNullOrBlank()) {
                    signingConfigs.getByName("release")
                } else {
                    signingConfigs.getByName("debug")
                }
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
            ndk {
                debugSymbolLevel = "FULL"
            }
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlin {
        compilerOptions {
            jvmTarget.set(JvmTarget.JVM_17)
            freeCompilerArgs.add("-opt-in=androidx.compose.material3.ExperimentalMaterial3Api")
        }
    }
    namespace = "ca.cgagnier.wlednativeandroid"
    lint {
        fatal += "MissingTranslation"
        checkTestSources = false
        ignoreTestSources = true
        checkDependencies = false
        abortOnError = true
    }
    testOptions {
        unitTests.isReturnDefaultValues = true
        unitTests.all {
            it.useJUnitPlatform()
        }
        screenshotTests.create("screenshotTest") {
            engineVersion = libs.versions.screenshot.get()
            // Allow up to 0.15% pixel difference to account for sub-pixel anti-aliasing differences
            // on scaled drawables across host platforms (e.g., macOS ARM64 vs Linux x86_64 in CI, ~0.13%).
            imageDifferenceThreshold = 0.0015f
            targetVariants.add("debug")
            dependencies {
                implementation(dependencies.platform(libs.androidx.compose.bom))
                implementation(libs.androidx.ui.tooling)
                implementation(libs.screenshot.validation.api)
            }
        }
    }
}

dependencies {
    implementation(project(":shared"))
    implementation(libs.androidx.graphics.shapes)
    implementation(libs.androidx.compose.ui.geometry)
    implementation(libs.androidx.compose.runtime)
    val composeBom = platform(libs.androidx.compose.bom)
    androidTestImplementation(composeBom)
    androidTestImplementation(libs.androidx.espresso.core)
    androidTestImplementation(libs.androidx.junit)
    androidTestImplementation(libs.androidx.ui.test.junit4)
    androidTestImplementation(libs.truth)
    androidTestImplementation(libs.androidx.room.testing)
    debugImplementation(libs.androidx.ui.test.manifest)
    debugImplementation(libs.androidx.ui.tooling)
    implementation(composeBom)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.adaptive)
    implementation(libs.androidx.adaptive.layout)
    implementation(libs.androidx.adaptive.navigation)
    implementation(libs.androidx.navigation3.runtime)
    implementation(libs.androidx.navigation3.ui)
    implementation(libs.androidx.lifecycle.viewmodel.navigation3)
    implementation(libs.androidx.core.splashscreen)
    implementation(libs.androidx.glance.appwidget)
    implementation(libs.androidx.glance.material3)
    implementation(libs.androidx.glance.preview)
    implementation(libs.androidx.glance.appwidget.preview)
    implementation(libs.androidx.lifecycle.process)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.material3)
    implementation(libs.androidx.room.runtime)
    implementation(libs.androidx.sqlite.bundled)
    implementation(libs.androidx.ui)
    implementation(libs.androidx.ui.graphics)
    implementation(libs.androidx.ui.tooling.preview)
    implementation(libs.core.ktx)
    implementation(libs.datastore)
    implementation(libs.datastore.core)
    implementation(libs.datastore.preferences)
    implementation(libs.koin.android)
    implementation(libs.koin.androidx.compose)
    implementation(libs.kotlinx.serialization.json)
    implementation(libs.kotlinx.coroutines.jdk9)
    implementation(libs.ktor.client.core)
    implementation(libs.ktor.client.okhttp)
    implementation(libs.ktor.client.websockets)
    implementation(libs.ktor.client.content.negotiation)
    implementation(libs.ktor.serialization.kotlinx.json)
    implementation(libs.lifecycle.viewmodel.ktx)
    implementation(libs.material)
    implementation(libs.material.kolor)
    implementation(libs.multiplatformmarkdownrenderer)
    implementation(libs.multiplatformmarkdownrenderer.m3)
    implementation(libs.multiplatformmarkdownrenderer.coil3)
    implementation(libs.coil3.compose)
    implementation(libs.okhttp)
    implementation(libs.protobuf.javalite)
    implementation(libs.semver)
    implementation(libs.kermit)
    implementation(libs.compose.material.icons)
    implementation(libs.zxing.core)
    implementation(libs.androidx.camera.camera2)
    implementation(libs.androidx.camera.lifecycle)
    implementation(libs.androidx.camera.view)
    testImplementation(libs.junit.jupiter)
    testImplementation(libs.selfie.runner.junit5)
    testImplementation(libs.mockk)
    testImplementation(libs.ktor.client.mock)
    testImplementation(libs.kotlinx.coroutines.test)
    testImplementation(libs.koin.test)
}

protobuf {
    // Configures the Protobuf compilation and the protoc executable
    protoc {
        // Downloads from the repositories
        artifact = libs.protoc.get().toString()
    }

    // Generates the java Protobuf-lite code for the Protobufs in this project
    generateProtoTasks {
        all().forEach {
            it.builtins {
                // Configures the task output type
                create("java") {
                    // Java Lite has smaller code size and is recommended for Android
                    option("lite")
                }
            }
        }
    }
}

tasks.withType<Test>().configureEach {
    if (name.contains("ScreenshotTest", ignoreCase = true)) {
        maxParallelForks = 1
    } else {
        maxParallelForks = (Runtime.getRuntime().availableProcessors() / 2).takeIf { it > 0 } ?: 1
    }
    // Pass -Pselfie command-line property to the test runner environment and system properties
    val selfieProp = providers.gradleProperty("selfie")
    if (selfieProp.isPresent) {
        systemProperty("selfie", selfieProp.get())
        environment("selfie", selfieProp.get())
    }
    // Track Selfie disk snapshot files for accurate up-to-date checks
    inputs.files(
        fileTree("src/test") {
            include("**/*.ss")
        },
    )
    // Optional: Improve console output for parallel tests
    testLogging {
        events("started", "passed", "skipped", "failed")
    }
    // 防挂死：单个测试超过 60 秒直接失败并报出类名，避免 CI 静默卡到 job 超时
    systemProperty("junit.jupiter.execution.timeout.default", "60s")
    systemProperty("junit.jupiter.execution.timeout.testable.method.default", "60s")
}

plugins {
    id("com.android.application")
}

android {
    namespace = "com.qigao.gcanvas.lifecycle"
    compileSdk = 35
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "com.qigao.gcanvas.lifecycle"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "1.0"

        ndk {
            abiFilters += "x86_64"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

abstract class StageNativeLibraries : Sync() {
    @get:OutputDirectory
    abstract val jniLibsDirectory: DirectoryProperty
}

val nativeInstall = layout.buildDirectory.dir("slate-install")
val buildNative by tasks.registering(Exec::class) {
    workingDir(rootProject.projectDir.resolve("../../.."))
    commandLine(
        "slate", "install", "--preset", "android-lifecycle",
        "--build-dir", layout.buildDirectory.dir("slate-build").get().asFile.absolutePath,
        "--prefix", nativeInstall.get().asFile.absolutePath,
        "--target", "gcanvas_android_lifecycle_test", "--components", "runtime"
    )
}
androidComponents.onVariants { variant ->
    val variantName = variant.name.replaceFirstChar { it.uppercaseChar() }
    val stageNative = tasks.register<StageNativeLibraries>("stage${variantName}Native") {
        dependsOn(buildNative)
        from(nativeInstall.map { it.dir("lib") })
        include("*.so")
        into(jniLibsDirectory.dir("x86_64"))
    }
    variant.sources.jniLibs?.addGeneratedSourceDirectory(
        stageNative, StageNativeLibraries::jniLibsDirectory
    )
}

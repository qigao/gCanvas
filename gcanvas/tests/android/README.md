# Android GLES lifecycle qualification

This is a self-testing Android application for the gCanvas OpenGLES + AndroidEGL path.

The app intentionally keeps one native `gCanvas::Context`, a custom color-matrix Material,
and its uploaded textures alive
while Java removes the first `SurfaceView` and creates a replacement `SurfaceView`.

The native sequence is:

1. create `AndroidEglHost` and `gCanvas::OpenGLES`
2. upload a persistent green texture
3. execute the shared image-material pixel cases, then render/read back a red first frame
4. `surfaceDestroyed` -> `AndroidEglHost::suspend(context)`
5. create a replacement Android Surface
6. `AndroidEglHost::resume(context, new_window)`
7. verify the same custom Material and parameters after resume, then draw the previously
   uploaded texture, text and analytic primitives
8. read back a green center pixel and report PASS

No gCanvas Context, shader program, font atlas, or test texture is recreated between steps 4 and 7.

The Gradle wrapper takes an Android x64 CMeta SDK from `CMETA_ROOT` and the SaltsBase SDK
declared by that CMeta release from `SALTS_BASE_ROOT`. It packages `libsalts.so` through
the imported target. The APK uses minimum API 26
and the existing API 35 emulator. Pinned nlohmann-json/PicoSHA2 header-only exports and
the SHA256-verified FreeType 2.14.3 source are restored through curl before native configure.
The runtime consumes the committed real Slang assets and contains no shader compiler.
The small local
`stb_image.h` shim intentionally disables file image loading because this qualification uses only
memory-backed image creation.

The single supported build path is Gradle 9.6.0 with AGP 9.4.0, JDK 17,
Android SDK 35, NDK 28.2.13676358 and CMake 3.22.1. Gradle builds and packages
the real JNI target and its imported Salts shared runtime. Do not generate
an alternative APK build pipeline or installer/consumer probes. HTTP 429 from
Maven Central is an external dependency-resolution failure, not a reason to
replace the production Android toolchain. The runtime test still requires
actual emulator execution and Surface replacement/pixel assertions.

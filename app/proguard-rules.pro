# Preserve JNI/reflection names and all retained members while allowing body
# optimization, including removal of release Log calls. No allowshrinking or
# allowobfuscation is used for these externally addressed entry points.
-keepclasseswithmembernames,allowoptimization,includedescriptorclasses class * {
    native <methods>;
}

-keep,allowoptimization @androidx.annotation.Keep class * { *; }
-keepclasseswithmembers,allowoptimization class * {
    @androidx.annotation.Keep <methods>;
}

# Vita bridge, provider and overlay classes are all used either by
# manifest reflection or native callbacks.
# VitaInstallBridge.onNativeProgress is invoked from JNI via GetStaticMethodID,
# so the whole class must survive shrinking.
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.NativeLib { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.HostToast { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.VitaInstallBridge { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.vita.Emulator { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.vita.HostBridge { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.vita.EmuSurface { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.vita.provider.VitaDocumentsProvider { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.vita.overlay.** { *; }
# The cheat bridge resolves its native entry points by JNI symbol name, and the
# cheat manager ViewModel is created reflectively by the ViewModel factory.
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.CheatBridge { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.ui.cheats.CheatManagerViewModel { *; }
# The archive expander calls these callback methods from native code by name
# (GetMethodID "isCancelled" / "onProgress"). includedescriptorclasses above keeps
# only the parameter class names, so keep the methods on the interfaces and on every
# implementation (Kotlin fun-interface lambdas compile to synthetic classes).
-keep,allowoptimization interface com.sbro.emucorev.core.NativeArchiveCancellation { *; }
-keep,allowoptimization interface com.sbro.emucorev.core.NativeArchiveProgressListener { *; }
-keepclassmembers,allowoptimization class * implements com.sbro.emucorev.core.NativeArchiveCancellation {
    boolean isCancelled();
}
-keepclassmembers,allowoptimization class * implements com.sbro.emucorev.core.NativeArchiveProgressListener {
    void onProgress(java.lang.String, long, long);
}
# Save-state JNI bridge resolves its entry points by symbol name.
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.core.SaveStateBridge { *; }
# These explicitly retained JNI classes intentionally use no @Keep annotation:
# AndroidX/Play Services consumer @Keep rules prohibit method-body optimization.
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.ui.savestates.SaveStatesViewModel { *; }
# Preserve app components referenced by manifest/shortcuts/providers.
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.MainActivity { *; }
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.EmuCoreVApp { *; }
-keep,allowoptimization,includedescriptorclasses class androidx.core.content.FileProvider { *; }

# NativeLibraryLoader loads ReLinker through reflection, so those names must stay stable
# once release shrinking/obfuscation is enabled.
-keep,allowoptimization,includedescriptorclasses class com.getkeepsafe.relinker.** { *; }

# Explicit game restarts and failed native shutdown recovery use ProcessPhoenix.
-keep,allowoptimization,includedescriptorclasses class com.jakewharton.processphoenix.** { *; }

# The Discord bridge resolves JNI symbols by class name, and the SDK is used
# reflectively from the isolated :discord process.
-keep,allowoptimization,includedescriptorclasses class com.sbro.emucorev.discord.DiscordNative { *; }
-keep,allowoptimization,includedescriptorclasses class com.discord.socialsdk.** { *; }

# Keep Kotlin metadata and annotations that Compose / reflection-adjacent code
# may rely on when stack traces or external libraries inspect them.
-keepattributes *Annotation*, InnerClasses, Signature, EnclosingMethod

# Apache Commons Compress references optional XZ/Zstd integrations. The app
# does not bundle those codecs, and R8 only needs to suppress the optional refs.
-dontwarn com.github.luben.zstd.ZstdInputStream
-dontwarn org.tukaani.xz.MemoryLimitException
-dontwarn org.tukaani.xz.SingleXZInputStream
-dontwarn org.tukaani.xz.XZInputStream

# Release has no Android logcat output. Preserve helpers that return strings or
# control results; only the logging sink calls themselves have no side effects.
-assumenosideeffects class android.util.Log {
    public static *** v(...);
    public static *** d(...);
    public static *** i(...);
    public static *** w(...);
    public static *** e(...);
    public static *** wtf(...);
    public static *** println(...);
}

# ConfigOverrides (GameProfileOverrides.kt) reads/writes VitaCoreConfig fields by
# reflection and persists the field names in per-game profiles, so R8 must neither
# rename nor remove them.
-keepclassmembers class com.sbro.emucorev.core.VitaCoreConfig {
    <fields>;
}

# JNI symbols are bound by class name: keep the names of every class that declares native methods
# (the members rule above keeps the methods; these keep the class names explicitly).
-keepnames class com.sbro.emucorev.core.vita.HostActivity
-keepnames class com.sbro.emucorev.core.input.RearTouchNative
-keepnames class com.sbro.emucorev.core.PerformanceStatsBridge
-keepnames class com.sbro.emucorev.data.NativeRetroArchShaderBridge
-keepnames class com.sbro.emucorev.core.NativeArchiveExpander

# Readable stack traces in release crash reports.
-keepattributes SourceFile,LineNumberTable
-renamesourcefileattribute SourceFile

# WorkManager keeps the class name of a request in its database and makes the worker by that name, also after an update of the app.
# GuestPackageInstallWorker is only there for requests of older versions: nothing in the code names it, so R8 removed it.
-keep,allowoptimization class com.sbro.emucorev.** extends androidx.work.ListenableWorker {
    public <init>(android.content.Context, androidx.work.WorkerParameters);
}

# Native code looks these up by name (GetMethodID) and binds JNI by symbol.
-keepclassmembers class com.sbro.emucorev.nativeui.shell.NativeShellActivity {
    public void onNative*(...);
    native <methods>;
}
-keepclassmembers class * extends com.sbro.emucorev.nativeui.shell.NativeShellActivity {
    public void onNative*(...);
}

# Firmware pack extractor entry points (bound by symbol).
-keepclassmembers class com.sbro.emucorev.nativeui.FirmwarePack {
    native <methods>;
}

# The JNI symbol names contain the class names: keep them even without the app's rules.
-keepnames class com.sbro.emucorev.nativeui.shell.NativeShellActivity
-keepnames class * extends com.sbro.emucorev.nativeui.shell.NativeShellActivity
-keepnames class com.sbro.emucorev.nativeui.FirmwarePack
-keepclassmembers class * extends com.sbro.emucorev.nativeui.shell.NativeShellActivity {
    native <methods>;
}

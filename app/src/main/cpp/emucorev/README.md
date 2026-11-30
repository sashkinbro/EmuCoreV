# EmuCoreV Native Layers

The native side is split into three layers:

1. `ECV` is the emulation core (derived from Vita3K, GPL notices kept in the sources). It is maintained here; there is no upstream sync.
2. `emucorev` adapter code translates API/build differences.
3. Android/JNI bridge code exposes EmuCoreV Java/Kotlin entry points.

Gradle enters the core CMake project directly:

```text
app/src/main/cpp/emucorev/ECV/CMakeLists.txt
```


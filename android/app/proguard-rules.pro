-keepclasseswithmembernames class dev.sailframe.remote.engine.Link {
    native <methods>;
}
-keepclassmembers class dev.sailframe.remote.engine.Link {
    void onNative(int, int, int, int, byte[]);
}
-keep class dev.sailframe.remote.input.KeyCapture { *; }

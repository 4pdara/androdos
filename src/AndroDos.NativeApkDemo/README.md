# Native-only signed APK development launcher

This standalone .NET 10 launcher executes only the two official-SDK/NDK-built,
apksigner-verified NativeActivity fixtures whose hashes were compiled into it.
It does not invoke any external Android engine (emulator, VM or third-party runtime).

The independent C++ engine runs ANativeActivity_onCreate and native window
callbacks in an AppContainer child. The launcher validates the isolation report
and every RGB pixel of the captured window. General APK installation, Java/DEX,
ART/JNI, assets and Android services remain unsupported.

[Verified execution and ready-to-run bundles](../../docs/NATIVE-APK-VALIDATION.md)
and [independent security review](../../docs/NATIVE-APK-SECURITY-REVIEW.md).

Build on the matching Windows architecture after generating the official fixtures:

```powershell
$trust = (Resolve-Path artifacts/native-apk/NativeApkTrust.g.cs).Path
dotnet publish src/AndroDos.NativeApkDemo -c Release -r win-x64 --self-contained true "-p:NativeApkTrustSource=$trust" -o artifacts/native-launcher
artifacts/native-launcher/AndroDos.NativeApkDemo.exe artifacts/native-apk/sample-a.apk --engine build-engine/Release/AndroDos.Engine.exe --abi x86_64 --output artifacts/fresh-native-a-run
```

ARM64 uses win-arm64 and arm64-v8a with the ARM64 engine. Output must be fresh.
There is no runtime trust extension. Do not mix APKs and launchers from different
builds. See the workflow for official fixture construction and both architectures.

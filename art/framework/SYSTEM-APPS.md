# System apps (M4 groundwork)

Status: draft for merge, on branch `ccr-c55602af-jrd5ji-gmsbase`. Evidence:
RUN_EVIDENCE (`docs/validation/windows-system-apps-2026-12-20.json`).

Google Play services, GSF and the Play Store run on a phone as privileged
system apps, with permission files from the system image
(docs/GOOGLE-SERVICES.md). This step builds the platform parts they need,
with no Google binary: a fixture system app of our own and a client app
prove each part in CI.

## Use

```
AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK.jar SHA256 DATA_ROOT APP_ID --system-apps FOLDER MANIFEST_SHA256
```

`FOLDER` is laid out as the device's `/system`:

- `priv-app/<Name>/<apk>` (privileged) and `app/<Name>/<apk>`: one package
  per directory, a base APK with its splits if it has any;
- `etc/permissions/*.xml` (`privapp-permissions-*.xml` and other
  permission files), `etc/sysconfig/*.xml`, `etc/default-permissions/*.xml`;
- `system-apps.sha256`: `androdos-system-apps 1`, then one
  `file <sha256> <bytes> <path>` line per file.

The caller pins the manifest by its SHA-256, as the Framework is pinned.

## What happens

1. **Staging (engine, `engine/src/sandbox.cpp` `stage_system_apps`).** The
   manifest must have the pinned SHA-256. Its paths must have one of the forms
   above, plain names, each once. The folder must hold exactly the listed
   files and the manifest, with no link. Each file is copied read-only to the
   run's `/system` and hashed as it is copied. Any difference refuses the run
   before the app starts, for example `Changed system apps file: <path>`.
   The proof reports `system_app_files`.
2. **Install (app process, `HostSystemApps.install`).** For each directory
   of `/system/priv-app` and `/system/app` (except the WebView provider's,
   art/framework/WEBVIEW-HOST.md), `HostPackageInstaller.installSystem` runs
   the original checks used for split installs (art/framework/SPLIT-APK.md):
   `ApkLiteParseUtils.parseClusterPackageLite`, the required split types,
   `PackageParser.parsePackage(dir, PARSE_IS_SYSTEM_DIR)` and
   `PackageParser.collectCertificates`. Every APK's signature is verified.
   As PackageManagerService's scan does, the package gets:
   - `FLAG_SYSTEM`, and `PRIVATE_FLAG_PRIVILEGED` in `priv-app`;
   - a UID of its own (from 10500);
   - the data directory `/data/user/0/<package>`, created as installd
     creates it.

   The host prints `ANDRODOS_SYSTEM_PACKAGE_INSTALLED` for each package, or
   `ANDRODOS_SYSTEM_PACKAGE_REFUSED`. A refused package is skipped, as
   PackageManager skips one at boot.
3. **System configuration.** The original `SystemConfig.readPermissions`
   reads `/system/etc/sysconfig` and then `/system/etc/permissions`, as
   `readAllPermissionsFromXml` begins. It reads:
   - the `privapp-permissions` allowlist;
   - the features (PackageManager's `hasSystemFeature`);
   - `allow-in-power-save` (the `deviceidle` service, so
     `PowerManager.isIgnoringBatteryOptimizations`).
4. **Install-time permissions.** The platform's protection levels come from
   framework-res's manifest in framework.jar. They are read with the original
   `ApkAssets` XML parser, because the legacy `PackageParser` refuses that
   manifest's `internal` permissions. Each requested permission is decided
   with PermissionManagerServiceImpl's rules, written here from that
   system_server code:
   - normal: granted;
   - signature: granted when signed like the defining package;
   - privileged: granted to a privileged app only when its
     `privapp-permissions` entry allows it (platform permissions). Otherwise
     it is refused, as a production device refuses it
     (`ro.control_privapp_permissions=enforce`). The host prints
     `ANDRODOS_PRIVAPP_PERMISSION_REFUSED`;
   - preinstalled: granted to system apps.
5. **Default grants (when the app attaches).** The original
   `DefaultPermissionGrantPolicy` finds and parses
   `/system/etc/default-permissions`. Its parser keeps only system packages
   that support runtime permissions. Each listed dangerous permission that
   the package requests is then granted, as `grantRuntimePermissions` grants
   it.
6. **Other packages.**
   - An app gets the normal permissions that a system app defines, if it
     requests them, as an app gets GSF's `READ_GSERVICES`.
   - **Services.** It can bind to a system app's exported service. The
     original ActivityThread creates the service from the system app's own
     `LoadedApk` and `Application`. The service's binder reaches the app
     through `IServiceConnection` and is called with `Binder.transact`. As
     ActiveServices does, a service that is not exported, or whose
     permission the caller does not hold, is refused: bind returns -1, so
     the app gets a `SecurityException`.
   - **Providers.** It can query a system app's exported content provider.
     The host creates the provider once, on the main thread, from the
     package's `LoadedApk` and `Application`, as
     `ActivityThread.installProvider` creates one. To open it, the caller
     must hold the provider's read or write permission
     (`checkContentProviderPermission`).
   - PackageManager reports system apps as packages: application and
     package info (signatures included), service and provider info, services
     by explicit component or package, and providers by authority.

## Limits (what real GMS still needs)

- **One process.** The system app runs in the app's process (one app per
  run-app process). Its code shares the app's Process UID. The provider's own
  per-call checks see the same UID, so only the open is checked. GmsCore's
  own processes (`com.google.android.gms.persistent`, `:ui`, ...) and
  persistent services that outlive an app need a system-app host process and
  Binder between AppContainers.
- The ActivityThread's context class loader is restored to the app's after
  a system app's code loads. `NetworkSecurityConfig` follows the last
  application loaded, as in a shared process on Android.
- **Not implemented yet for system apps:**
  - native libraries (`lib/x86_64`);
  - activities and broadcast receivers;
  - restricted-permission and background-permission details of default
    grants;
  - updates of system apps;
  - partitions other than `/system`.

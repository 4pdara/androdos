#include "elf.hpp"
#include "sandbox.hpp"
#include "native_activity.hpp"
#include <iostream>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    try {
        if (argc == 2 && std::wstring(argv[1]) == L"doctor") {
            std::cout << "{\"product\":\"AndroDos.Engine\",\"version\":\"0.8.0-dev\",\"milestone\":\"native-activity-apk\","
                "\"art_palette_bridge\":true,\"aosp_thread_keys\":true,\"pthread_default_joinable_port\":true,\"aosp_mutex_cond_components\":true,\"aosp_once_components\":true,\"guest_resource_abi\":true,\"linux_syscalls\":false,\"bionic\":false,\"native_activity_entry\":true,\"native_only_apk_development_fixtures\":true,\"jni\":false,\"native_elf_dynamic_tls\":true,\"dependency_linker\":true,\"elf64_parser\":true,\"experimental_probe_loader\":true,\"art\":false,\"android_apk\":false,"
                "\"uses_external_compatibility_engine\":false,\"sandbox_self_test_required\":true,\"window_modes\":true,\"microg\":true,\"microg_settings\":true,\"system_app_processes\":true,\"arm64_apps\":true,\"arm32_apps\":true,\"background_apps\":true,\"wakes_apps\":true,\"opens_links\":true,\"blocks_ads\":true,\"blocks_sites\":true}\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[1]) == L"inspect-elf") {
            const auto bytes = androdos::read_elf(argv[2]); const androdos::ElfFile file(bytes);
            std::cout << "{\"elf64\":true,\"machine\":" << file.machine << ",\"image_bytes\":" << file.image_size
                << ",\"segments\":" << file.segments.size() << ",\"executed\":false}\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[1]) == L"self-test") return androdos::self_test(argv[2]);
        if (argc == 4 && std::wstring(argv[1]) == L"native-activity") return androdos::native_activity_main(argv[2], argv[3]);
        if (argc == 7 && std::wstring(argv[1]) == L"art-activity-probe")
            return androdos::art_java_test(argv[2], argv[3], androdos::narrow(argv[4]), argv[5], androdos::narrow(argv[6]));
        if (argc == 7 && std::wstring(argv[1]) == L"art-compiled-test")
            return androdos::art_compiled_test(argv[2], argv[3], androdos::narrow(argv[4]), androdos::narrow(argv[5]),
                                               androdos::narrow(argv[6]));
        if (argc == 5 && std::wstring(argv[1]) == L"art-java-test")
            return androdos::art_java_test(argv[2], argv[3], androdos::narrow(argv[4]));
        if (argc >= 8 && std::wstring(argv[1]) == L"run-app") {
            // Options after the six operands: --internet, --split SPLIT.apk
            // (repeatable) for split APKs of a base APK file,
            // --system-apps FOLDER SHA256 for system apps from a pinned folder,
            // and --window MODE, the app's window (art/framework/WINDOW-HOST.md
            // "Window modes"): auto (phone for a portrait-locked or
            // phone-only app, else regular), phone (412x915 dp, portrait),
            // tablet (1280x800 dp, landscape), regular (1280x800 dp where
            // Windows puts it, as without the option) or fullscreen. With a
            // mode, a size and position the user gives the window is kept in
            // DATA_ROOT/APP_ID/window-placement.txt for the next run in the
            // same mode; without one nothing is kept.
            bool internet = false, valid = true, start_hidden = false, block_ads = false;
            std::vector<std::wstring> splits;
            std::wstring system_apps, window_mode, kept_ads;
            androdos::BlockedSites sites;
            std::string system_apps_sha256;
            for (int i = 8; i < argc && valid; ++i) {
                const std::wstring option(argv[i]);
                if (option == L"--internet" && !internet) internet = true;
                // Without a window, behind its icon in the notification area (art/framework/BACKGROUND-HOST.md "Woken").
                else if (option == L"--start-hidden" && !start_hidden) start_hidden = true;
                else if (option == L"--block-ads" && !block_ads) block_ads = true;  // docs/ADS.md
                // A domain of the list that this app may reach all the same.
                else if (option == L"--keep-ads-of" && i + 1 < argc && androdos::plain_domain(argv[i + 1]) && kept_ads.size() < 200)
                    kept_ads += (kept_ads.empty() ? L"" : L",") + std::wstring(argv[++i]);
                // Kinds of sites that the app does not find, the user's own lists, and YouTube's restricted mode (docs/SITES.md).
                else if (option == L"--block-sites" && sites.kinds.empty() && i + 1 < argc && androdos::site_kinds(argv[i + 1])) sites.kinds = argv[++i];
                else if (option == L"--sites-allowed" && sites.allowed.empty() && i + 1 < argc && androdos::plain_domains(argv[i + 1])) sites.allowed = argv[++i];
                else if (option == L"--sites-refused" && sites.refused.empty() && i + 1 < argc && androdos::plain_domains(argv[i + 1])) sites.refused = argv[++i];
                else if (option == L"--safe-youtube" && !sites.safe_youtube) sites.safe_youtube = true;
                else if (option == L"--split" && i + 1 < argc) splits.push_back(argv[++i]);
                else if (option == L"--system-apps" && system_apps.empty() && i + 2 < argc) {
                    system_apps = argv[++i];
                    system_apps_sha256 = androdos::narrow(argv[++i]);
                    valid = !system_apps.empty();
                } else if (option == L"--window" && window_mode.empty() && i + 1 < argc) {
                    window_mode = argv[++i];
                    valid = androdos::valid_window_mode(window_mode);
                } else valid = false;
            }
            if (valid) return androdos::run_app(argv[2], argv[3], argv[4], androdos::narrow(argv[5]), argv[6], argv[7], internet, splits,
                                                system_apps, system_apps_sha256, window_mode, start_hidden, block_ads, kept_ads, sites);
        }
        // Started by run-app, never by hand (art/framework/SYSTEM-APPS.md "Processes of their own").
        if (argc == 8 && std::wstring(argv[1]) == L"system-host")
            return androdos::system_host(argv[2], argv[3], androdos::narrow(argv[4]), argv[5], argv[6], androdos::narrow(argv[7]));
        if (argc == 8 && std::wstring(argv[1]) == L"system-start")
            return androdos::system_start(argv[2], argv[3], androdos::narrow(argv[4]), argv[5], argv[6], androdos::narrow(argv[7]));
        if (argc == 10 && std::wstring(argv[1]) == L"system-app")
            return androdos::system_app(argv[2], argv[3], androdos::narrow(argv[4]), argv[5], argv[6], androdos::narrow(argv[7]),
                                        std::wcstoul(argv[8], nullptr, 10), std::wcstoul(argv[9], nullptr, 10));
        if (argc == 3 && std::wstring(argv[1]) == L"gpu-diagnose") return androdos::gpu_diagnose(argv[2]);
        if (argc > 2 && std::wstring(argv[1]) == L"--internal-gpu-diagnose") return androdos::gpu_diagnose_child(argc, argv);
        if (argc > 2 && std::wstring(argv[1]) == L"--internal-java") return androdos::internal_child(argc, argv, true);
        if (argc > 2 && std::wstring(argv[1]) == L"--internal-app") return androdos::internal_child(argc, argv, true);
        if (argc > 2 && std::wstring(argv[1]) == L"--internal-native") return androdos::internal_child(argc, argv, true, true);
        if (argc > 2 && std::wstring(argv[1]) == L"--internal-guest") return androdos::internal_child(argc, argv, true);
        if (argc > 2 && std::wstring(argv[1]) == L"--internal-control") return androdos::internal_child(argc, argv, false);
        std::cerr << "AndroDos.Engine doctor | inspect-elf FILE | self-test PROBE.so | native-activity ELF FRESH_OUTPUT\nNativeActivity supports a finite native-only subset. Use the separate signed-fixture APK launcher. art-java-test and art-activity-probe are trusted-fixture diagnostics.\nrun-app RUNTIME APK|FOLDER FRAMEWORK.jar FRAMEWORK_SHA256 DATA_ROOT APP_ID [--internet] [--split SPLIT.apk ...] [--system-apps FOLDER MANIFEST_SHA256] [--window auto|phone|tablet|regular|fullscreen] [--start-hidden] [--block-ads [--keep-ads-of DOMAIN ...]] runs an APK in its own persistent AppContainer (product run, in qualification); a FOLDER holds base.apk and its split APKs, as a phone stores an app installed from Google Play, and --split adds a split APK to an APK file; --internet grants network access (internetClient); --system-apps installs the system apps of a folder pinned by its manifest's SHA256; --window opens the app as a phone (412x915 dp), a tablet (1280x800 dp), a regular window or full screen (auto: phone for portrait-locked or phone-only apps) and keeps the size the user gives it; --start-hidden starts it behind its icon in the notification area; --block-ads does not let it find ad servers, but those of --keep-ads-of.\ngpu-diagnose RUNTIME prints the GPU path's view of this PC (adapters, Direct3D 11, ANGLE displays) outside and inside an AppContainer as JSON.\n";
        return 2;
    } catch (const std::exception& error) { std::cerr << error.what() << "\n"; return 1; }
}

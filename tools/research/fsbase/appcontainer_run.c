// Minimal AppContainer launcher for the FS-base research probe.
// Usage: appcontainer_run.exe <absolute path to exe>
// Creates (or reuses) a disposable AppContainer profile with no capabilities,
// grants it read/execute on the exe and its directory, runs the exe with
// PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, relays its stdout, and returns
// its exit code.
//
// Build: x86_64-w64-mingw32-gcc -O1 -static -municode -o appcontainer_run.exe appcontainer_run.c -luserenv -ladvapi32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <userenv.h>
#include <stdio.h>
#include <wchar.h>

static const wchar_t *kName = L"androdos.research.fsbase";

static DWORD grant(const wchar_t *path, PSID sid, DWORD inherit) {
    PACL old_dacl = NULL, new_dacl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    DWORD rc = GetNamedSecurityInfoW(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &old_dacl, NULL, &sd);
    if (rc) return rc;
    EXPLICIT_ACCESSW ea;
    ZeroMemory(&ea, sizeof ea);
    ea.grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
    ea.grfAccessMode = GRANT_ACCESS;
    ea.grfInheritance = inherit;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea.Trustee.ptstrName = (LPWSTR)sid;
    rc = SetEntriesInAclW(1, &ea, old_dacl, &new_dacl);
    if (!rc) rc = SetNamedSecurityInfoW((LPWSTR)path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, new_dacl, NULL);
    LocalFree(new_dacl);
    LocalFree(sd);
    return rc;
}

int wmain(int argc, wchar_t **argv) {
    if (argc < 2) { fwprintf(stderr, L"usage: appcontainer_run <exe>\n"); return 2; }
    const wchar_t *exe = argv[1];

    PSID sid = NULL;
    HRESULT hr = CreateAppContainerProfile(kName, L"AndroDos FS base probe", L"Disposable research container", NULL, 0, &sid);
    if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) hr = DeriveAppContainerSidFromAppContainerName(kName, &sid);
    if (FAILED(hr)) { fwprintf(stderr, L"AppContainer profile failed: 0x%08lx\n", (unsigned long)hr); return 3; }

    wchar_t dir[MAX_PATH];
    wcsncpy(dir, exe, MAX_PATH - 1);
    dir[MAX_PATH - 1] = 0;
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) *slash = 0;
    DWORD g1 = grant(dir, sid, SUB_CONTAINERS_AND_OBJECTS_INHERIT);
    DWORD g2 = grant(exe, sid, NO_INHERITANCE);
    if (g1 || g2) fwprintf(stderr, L"grant dir=%lu exe=%lu\n", g1, g2);

    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return 4;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 2, 0, &size);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, size);
    if (!InitializeProcThreadAttributeList(attrs, 2, 0, &size)) return 5;
    SECURITY_CAPABILITIES caps;
    ZeroMemory(&caps, sizeof caps);
    caps.AppContainerSid = sid;
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &caps, sizeof caps, NULL, NULL)) return 6;
    HANDLE inherit[1] = {wr};
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, NULL, NULL)) return 7;

    STARTUPINFOEXW si;
    ZeroMemory(&si, sizeof si);
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = wr;
    si.StartupInfo.hStdError = wr;
    si.StartupInfo.hStdInput = NULL;
    si.lpAttributeList = attrs;

    wchar_t cmd[MAX_PATH + 4];
    swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, NULL, dir, &si.StartupInfo, &pi)) {
        fwprintf(stderr, L"CreateProcess in AppContainer failed: %lu\n", GetLastError());
        return 8;
    }
    CloseHandle(wr);
    char buf[4096];
    DWORD n;
    while (ReadFile(rd, buf, sizeof buf, &n, NULL) && n) fwrite(buf, 1, n, stdout);
    fflush(stdout);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DeleteProcThreadAttributeList(attrs);
    DeleteAppContainerProfile(kName);
    FreeSid(sid);
    return (int)code;
}

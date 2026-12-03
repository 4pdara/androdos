#pragma once
namespace art::windows {
unsigned long InitializeCrashDiagnostics() noexcept;
void FlagCrashAbort() noexcept;
}

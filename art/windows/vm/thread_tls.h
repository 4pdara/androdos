#pragma once

namespace art::windows {
// One native TLS slot belongs to the pinned ART image for its process lifetime.
// Reads never allocate emulated TLS storage, including on unattached threads.
unsigned long InitializeThreadTls() noexcept;
unsigned long SetCurrentArtThread(void* thread) noexcept;
void* CurrentArtThread() noexcept;
}  // namespace art::windows

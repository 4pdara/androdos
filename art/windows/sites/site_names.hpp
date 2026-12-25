// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What an app's lookups and pages ask before they go to a name (docs/ADS.md, docs/SITES.md). In the VM's module.
#pragma once
#include <cstddef>

// AndroDosArtVmSiteName's answers. ADR_SITE_ASK: only a service can tell, and the caller said that it cannot wait.
// ADR_SITE_NO_ANSWER: the service could not be asked, so the name is refused as well: cutting it off would otherwise
// switch the blocking off.
enum {ADR_SITE_OPEN=0,ADR_SITE_REFUSED=1,ADR_SITE_NO_ANSWER=2,ADR_SITE_ASK=3};
extern "C" int AndroDosArtVmSiteName(const wchar_t* name,size_t length,int wait) noexcept;
// 1: the name is not to be found, as an ad server's or as a blocked site's. It may wait for a service for some seconds.
extern "C" int AndroDosArtVmRefusedName(const wchar_t* name,size_t length) noexcept;
// The name to look up in place of a search engine's or YouTube's own, whose servers there leave out what is not for children
// (as each of them offers to networks); null: the name itself.
extern "C" const wchar_t* AndroDosArtVmSafeName(const wchar_t* name,size_t length) noexcept;

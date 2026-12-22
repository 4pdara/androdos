// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include <string>

namespace androdos {
// Whether a link may be opened: http or https with a host and no user name,
// plain printable ASCII, at most 2048 characters, none that a command line or
// a shell could read as something else.
bool web_link(const std::string& url);
// A file name for the Save dialog from what the app suggests: no folders, no
// characters or names Windows does not allow, none that hide or turn around
// text, at most 120 characters.
std::wstring suggested_name(const std::wstring& name);
// Whether a file of this name (as suggested_name gives it) may be put in the
// user's Downloads without a question: not one Windows runs or acts on when a
// folder is only looked at.
bool quiet_name(const std::wstring& name);
// A name to show inside a question: on one line, nothing that hides or turns
// around text, at most 80 characters.
std::wstring shown_name(const std::wstring& name);
}  // namespace androdos

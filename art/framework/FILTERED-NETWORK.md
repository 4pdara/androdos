# The internet behind a filter

An internet filter, a company's network or an antivirus program puts a certificate of its own into Windows and signs web sites with
it, and often has Windows send everything through a proxy. Browsers on the PC follow both. This is how apps do.
**No real filter was tried: the gate has one of its own.** Its run of 24 December 2026 (51584654881, Server 2022 and 2025) passed for HTTPS and
HTTP, 3 MB there and back, 24 requests at once, the exceptions, the script and the page in a WebView. It found three faults, corrected
since and not yet run again: a company's certificate was left out where Windows holds hundreds, a proxy turned on while the app ran was
not told to an app that had asked nothing about the network, and a WebView did not ask the app about a bad certificate.

AndroDos holds, installs and downloads no filter's certificate. It reads what somebody already put into this PC's Windows, so no
list of filters is kept, and any one that installs its certificate in Windows is meant to work.

## Certificates

`engine/src/windows_roots.cpp`, at each start of an app that may use the internet:

- It reads Windows' stores of trusted roots in the registry: this PC's, this user's, a policy's and a company's. Not AuthRoot, which
  Microsoft fills on every PC: for those, Android's own list decides, as on a phone.
- It takes a certificate only if it is an authority's, valid now, meant for web sites, not in Windows' list of distrusted ones, not
  one of Windows' own (Microsoft's, time stamps), and not in Android's list already. At most 1024, a company's and a policy's first.
- With any, `DATA_ROOT\APP_ID\cacerts` holds Android's files and these; the app reads that folder, which it cannot change, as
  `/system/etc/security/cacerts` (`guest_system_mount.hpp`). It is made anew only when one of the lists changed. Without any there is
  no such folder. The runtime all apps share stays as it is.
- The log has only the numbers: `ANDRODOS_WINDOWS_ROOTS added= refused= made=`.

An app that accepts only its own certificates (pinning), or carries its own list, as Firefox does, still refuses the filter's, as on a
phone. That is the app's protection and stays.

## The proxy

- **Who decides:** Windows, for every address (`engine/src/proxy.cpp`): the proxy that is set, its exceptions, a script (PAC), or the
  network's own script where Windows is set to look for one.
- **What the app gets:** while Windows uses a proxy, one of the app's own process on 127.0.0.1 (`art/windows/java/framework_proxy.cpp`),
  as Android does for a proxy script. `ConnectivityManager`, `LinkProperties`, the Java properties and `PROXY_CHANGE_ACTION` name it.
  Windows lets no other program connect to it. Without a proxy in Windows, none of this exists.
- **Why:** a filter's proxy is often on this PC, where Windows lets no AppContainer connect. The engine connects to it and hands the
  socket over, and only to a proxy it named itself for an address the app asked about.
- An address that goes directly the app's process connects to itself, with its own rights.
- A change of Windows' setting is seen within about five seconds, from the app's start on. **WebView takes the proxy at its start:** an app with an open page
  has to be started again.

Not here: a SOCKS proxy; a proxy that asks for Windows' own sign-in (NTLM, Kerberos). An app that opens connections without asking for a
proxy goes past it, as on Android; a filter that needs the proxy blocks it then.

## Tests

`engine/tests/proxy_tests.cpp` (settings, exceptions, requests; hostile ones too). `scripts/filtered-windows-tests.py`, the filtered
network gate, on GitHub's machines only: certificates made for the run and removed after it.

# Blocked sites by kind (stage 2)

The plan: [BLOCKING-PLAN.md](BLOCKING-PLAN.md), section E. What was measured of the lists: [SITE-LISTS.md](SITE-LISTS.md). **State, 24 December 2026: written
end to end, tried on Linux in parts and with Cloudflare's service itself; the Windows gate (`scripts/sites-windows-tests.py`) has not passed yet.**

## How it works

| Way to a site | Where it is refused |
|---|---|
| Java, bionic, the NDK's resolver | the lookup (`art/windows/sites/site_names.cpp`, asked by `owned_sockets.cpp`, `bionic_runtime.cpp`, `ndk_net.cpp`): the name does not exist |
| An app behind a Windows proxy, which looks up nothing | the app's own proxy (`framework_proxy.cpp`): 403 |
| A page in a WebView | `on_request` in the bridge: a page of ours that says that the site is blocked. A page that only the service can tell about waits for its answer; a request inside a page goes by the lists and by answers that are there already |
| A page that a server sends on to another site | `NavigationStarting`: the refused address is opened again, which brings our page |

- **Options** (`run-app`): `--block-sites KINDS`, `--sites-allowed` and `--sites-refused` (domains with commas), `--safe-youtube`. An app does not start when a kind is
  blocked and the file is missing. The manager gives them to every app with INTERNET (`SiteBlocking.cs`, the card "Blocked sites" in the settings, `AndroDos.Cli sites`).
- **The service does not answer:** no site opens, and the page says so with a button to try again. Otherwise cutting it off would switch the blocking off.
- **Safe search** comes with `adults`: by name for lookups (`safe_search.hpp`), by the request's address in a WebView.
- **The log** has the kind and a count, never a name. The app's page shows the count.
- **Privacy:** Cloudflare gets the names of sites and the PC's IP address, only after the user agreed (`SitesAskText`). The policy says so in three languages, with its date.

## Decisions

| Kind (`site_lists.hpp`) | Asked of | Names in the file |
|---|---|---|
| `adults` | Cloudflare for Families (`family.cloudflare-dns.com`) | - |
| `gambling` | the file | 76,233 |
| `dating` | the file | 1,482 |
| `violence` | the file; weak, sites of gore only, and the switch says so | 104 |
| `drugs` | the file; weak, our own names only | 21 |
| `fraud` | Cloudflare (`security.cloudflare-dns.com`; already in Families when `adults` is on): known phishing and malware, and the switch says no more | - |
| `sects` | nothing: the owner asked for it, no list can be answered for (SITE-LISTS.md); **open, the owner decides** | - |
| `crypto` | the file: exchanges, wallets, coin sites | 1,287 |
| `around` | the file: VPN, proxy sites, public secure DNS, Tor | 5,016 |

- **Only lists that AndroDos may carry**: public domain, CC0, MIT, BSD, with their notices (`NOTICE.site-lists.txt`). HaGeZi (GPL-3.0) finds three times as many
  gambling sites; whether the user's PC may fetch it is a lawyer's question, and nothing waits for it.
- The file holds a number of 64 bits for each name, no names. `scripts/site-lists-generate.py --fetch` makes it anew, `--check` (in CI) tests that it is whole,
  that our own names are in it, and that some 90 names that people need are not. A new file comes with a new version of AndroDos.
- Our own names, and the names that a list has wrongly, are in `art/windows/sites/names/KIND.txt` (`!` before a name: never refused).
- **The switches are not wholly apart:** Families also refuses most drug and gore sites. With `adults` on they are refused whatever the other switches say. Its answer does not
  say which kind it was, so neither does AndroDos's page.
- A refusal is `EDE 17` for adults, `EDE 16` for phishing and malware. Both count.
- AndroDos's own questions to Cloudflare do not pass the `around` list; an app that asks for the same names is refused.
- **Limits:** WebSockets of a page do not pass `on_request`. An app with a proxy that is no WebView gets no safe search by name. An app with a resolver's address in it (1.1.1.1) asks no name. Dynamic DNS is left out: homes' own servers and cameras live there.

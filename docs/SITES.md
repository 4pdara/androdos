# Blocked sites by kind (stage 2)

The plan: [BLOCKING-PLAN.md](BLOCKING-PLAN.md), section E. What was measured of the lists: [SITE-LISTS.md](SITE-LISTS.md). **State, 24 December 2026: the sites gate passed on
Windows Server 2022 and 2025** ([51629307761](https://github.com/4pdara/androdos/actions/runs/51629307761)): by the lists, by Cloudflare's service and with it cut off, for Java, native code,
pages and the requests of pages; safe search and YouTube's restricted mode by name. The full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495) passed with it. Real browsers with the blocking on have not been tried.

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

## Apps (stage 3)

`AppBlocking.cs`. AndroDos refuses to add and to open a browser (a switch, off), a VPN app (with the kind `around`), and any app that the user chose. The check is in
`LibraryService.ImportAsync` and `LaunchAsync`, which every way goes through: a file, the store, an app that installs another, a link, a message for a closed app, the command line
(`AndroDos.Cli block`). Files of a blocked app are not deleted, and an app that runs already goes on until it closes.

- **A browser** takes every address of the web: a filter with VIEW, BROWSABLE and http(s) and nothing narrower than the scheme (no host but `*`, no path, no type), or the category
  APP_BROWSER. **A VPN app** has a service with BIND_VPN_SERVICE. Tried on 24 December 2026 on 17 real apps: Fennec, DuckDuckGo (both kinds), Privacy Browser, FOSS Browser and Chromium
  are browsers; OpenVPN and Mullvad are VPN apps; VLC, mpv, Nextcloud, NewPipe, LibreTube, Wikipedia, AntennaPod, Metrolist and others are neither. URLCheck counts as a browser: it does open every address.
- The user's own word goes first ("My apps": installed ones by a switch, others by package or by the address of their page in a store).
- Not known from the file: apps for adults. The user chooses those.

## The lock (stage 3)

`BlockingLock.cs`. The blocking of sites and apps (not of ads) is written, as one line, to `HKLM\SOFTWARE\Policies\AndroDos\Users\SID`, where only an administrator writes, and goes over
the settings of the user whenever they are read. A change of the blocked kinds or lists is then refused; everything else in the settings changes as before.

- **Windows asks, not AndroDos.** What runs with the administrator's rights is Windows' own `reg.exe`, with all that it writes on its command line. A program of ours lies in the
  user's folder, where a child could put another in its place before a parent approves it.
- **For one Windows account**: a parent who locks the child's account is not locked in their own.
- It stays after AndroDos is removed and installed again; otherwise removing would unlock. To leave nothing behind: unlock, then remove.
- **Up to 1,800 characters** (some 100 sites); a longer choice is not locked, and the program says so.
- The line, with the user's own lists of sites, can be read by the other accounts of this PC.
- **What it does not hold:** an account that is an administrator (one click on "Yes"), other programs, and an older AndroDos, which knows no lock. The card in the settings says the first two.
- Taking the lock away keeps the blocking as it was, as the user's own choice.

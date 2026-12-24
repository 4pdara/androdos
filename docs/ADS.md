# Ads in apps

The owner's request of 24 December 2026: block ads in every app that shows them, with one switch for all
apps and one for each app. On by default. Nothing of this has passed on Windows yet.

**Nothing more is built before the owner decides on [BLOCKING-PLAN.md](BLOCKING-PLAN.md)** (24 December 2026), which also corrects this file: the list, the
answer in pages, and what is on by default.

## How

No VPN, no change to the app's files, no code put into the app: an app asks AndroDos for the address of a
server, and while ads are blocked AndroDos answers for the ad servers that there is no such name, as a phone
does on a network that does not know it.

| Who asks | Where it is refused |
|---|---|
| Java (`InetAddress`, OkHttp, HttpURLConnection, the ad libraries) | `android_getaddrinfo` in `art/windows/java/owned_sockets.cpp` |
| Native code (`getaddrinfo`, `gethostbyname`) | `dns_answer` in `art/windows/java/bionic_runtime.cpp` |
| Native code's own queries (`android_res_nquery`, Cronet) | `resolve_query` in `art/windows/java/ndk_net.cpp`: NXDOMAIN |
| A page in the app (WebView2 looks names up itself) | `on_request` in the bridge: an empty answer, status 204 |

All of them ask one function, `AndroDosArtVmAdName` (`art/windows/ads/ad_names.cpp`). The engine turns it on with
`run-app --block-ads` (`ANDRODOS_BLOCK_ADS=1` for the app's process; not for microG's). `doctor` says
`"blocks_ads":true`; the manager passes the option only to an engine that says so, and only for an app with
the INTERNET permission. A choice holds from the app's next start.

The log has `ANDRODOS_ADS not-found=NAME count=N` for the first 40 names: a name of the list, nothing of the user's.

## The names

`scripts/ad-names-generate.py` makes `art/windows/ads/ad_names.inc`:

- `DOMAINS`, written for AndroDos: whole domains that only serve ads. Every name in them is refused.
- AdAway's default blocklist (CC BY 3.0, credited in the third-party notices), each name for itself.
- `KEPT` is taken out of it: services that count visits, open links, report crashes or send messages.
  Their loss breaks an app and removes no ad.

A new list is a new version of AndroDos: nothing is downloaded while an app runs, and no server learns which
apps or names the user has.

## Limits

- Ads that come from the app's own server (YouTube, Facebook, Spotify) have no name of their own. They stay.
- An app that carries its own way to look names up (DNS over HTTPS) goes around the list.
- "Watch an ad for a reward" gives no reward; the user turns the blocking off for that app.
- An app that checks whether its ads arrive may ask to turn the blocking off. AndroDos does not hide from it.
- In a page, frames inside a frame of another site may not pass `on_request`.

## What other blockers do, and what is taken from them

Read on 24 December 2026, for ideas only; no code of theirs is used (AdAway, BlockAds, Ad-Free, RethinkDNS, DuckDuckGo's
app tracking protection; Blokada's and personalDNSfilter's technical pages could not be read).

- What breaks apps is above all services that are not ads but stand in the lists: sign-in, links, measuring (AdAway's page of
  problematic apps names `graph.facebook.com`, `t.co`; DuckDuckGo exempts `dpm.demdex.net`, `api2.branch.io`). That is `KEPT`.
- Short lists break less than long ones (AdAway's advice). The list has 4,981 names and no list of trackers beside it.
- A whole app can be let out: here too.
- **To do:** say on the app's page how many requests were refused in its last run, so that the user sees whether the blocking is
  what broke it.
- **To do, sound ads (Ad-Free's idea):** a player tells Android what it plays. When it says that an ad plays, AndroDos can turn
  the app's sound off until the ad ends. It does not skip the ad. Spotify is the case to examine; Ad-Free's authors warn that a
  service may block an account for a time. Off by default for that reason, and not begun.
- Video ads inside YouTube come from the servers of the videos themselves. No way is known that changes neither the app nor the
  video's servers; AndroDos promises nothing there.

## Choices

`Settings.ShowAds` (all apps) and `ManagedApp.ShowsAds` (one app). In the program: Settings, "Ads"; and the app's
page, "Ads". Command line: `ads block|show` and `ads APP_ID block|show`.

## Law

For a lawyer before the public launch: blocking at the user's choice was held lawful in Germany (BGH, I ZR 154/16,
2018), while I ZR 131/23 (2025) sent back a claim that changing a web page's program is an adaptation of it. AndroDos
changes no app and no page, and refuses requests.

## Checks

- `engine/tests/ad_names_tests.cpp`: the matcher; `ad-names-generate.py --check`: the list is in order.
- `tests/AndroDos.Tests`: which start gets `--block-ads`.
- On Windows, `apps-windows-tests.py`: `ads` (Java) and `ndk_ads` (native): the servers do not exist, `localhost` does.
- On Windows, `webview-windows-tests.py`: an ad script in a page gets 204 in the first run, which has no network, and is
  let through in the second run, which does not block.

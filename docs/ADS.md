# Ads in apps

The owner's request of 24 December 2026: block ads in every app that shows them, with one switch for all apps and one for each app. This is
stage 1 of [BLOCKING-PLAN.md](BLOCKING-PLAN.md), which the owner approved the same day. **The ads gate passed on Windows Server 2022 and 2025**
([51620463918](https://github.com/4pdara/androdos/actions/runs/51620463918)): four kinds of Google's test ads come without the blocking and none with it, and the app
goes on. The WebView gate passed too (51622546133). The full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495) passed with it. Real apps with ads have not been tried.

## How

No VPN, no change to the app's files, no code put into the app: an app asks AndroDos for the address of a
server, and while ads are blocked AndroDos answers for the ad servers that there is no such name, as a phone
does on a network that does not know it, and in a phone's words ("No address associated with hostname").

| Who asks | Where it is refused |
|---|---|
| Java (`InetAddress`, OkHttp, HttpURLConnection, the ad libraries) | `android_getaddrinfo` in `art/windows/java/owned_sockets.cpp` |
| Native code (`getaddrinfo`, `gethostbyname`) | `dns_answer` in `art/windows/java/bionic_runtime.cpp` |
| Native code's own queries (`android_res_nquery`, Cronet) | `resolve_query` in `art/windows/java/ndk_net.cpp`: NXDOMAIN |
| A page in the app (WebView2 looks names up itself) | `on_request` in the bridge: 403; an empty page for a frame. Also frames of other sites and workers, where WebView2 is new enough (`ICoreWebView2_22`) |

All of them ask one function, `AndroDosArtVmAdName` (`art/windows/ads/ad_names.cpp`). The engine turns it on with
`run-app --block-ads` (`ANDRODOS_BLOCK_ADS=1` for the app's process; not for microG's). `doctor` says
`"blocks_ads":true`; the manager passes the option only to an engine that says so, and only for an app with
the INTERNET permission. A choice holds from the app's next start.

The log has `ANDRODOS_ADS blocked=1` and then `ANDRODOS_ADS not-found=NAME count=N` for the first 40 requests, every tenth after them and every
thousandth after a thousand: a name in the list's domains, nothing of the user's. The app's page in AndroDos shows the last run's number
(`AdBlocking.LastRun`), so that the user sees whether the blocking is what changed the app.

## The names

`scripts/ad-names-generate.py` holds AndroDos's own list of 152 domains and makes `art/windows/ads/ad_names.inc`. Every name in a domain is refused,
but `KEPT` (InMobi's consent screens). No name comes from another project's list: AdAway's, which the first version carried, caught fewer ad networks
of apps and broke more apps (BLOCKING-PLAN.md, A1). `FINE` in the script are names that must never be refused; `--check` proves it.

Amazon's own apps reach `amazon-adsystem.com` (`--keep-ads-of`, `AdBlocking.KeptFor`): on AdAway's page of problematic apps they stand among the ones that break.

A new list is a new version of AndroDos: nothing is downloaded while an app runs, and no server learns which apps or names the user has.

## Limits

- Ads that come from the app's own server (YouTube, Facebook, Spotify) have no name of their own. They stay.
- An app that carries its own way to look names up (DNS over HTTPS) goes around the list.
- "Watch an ad for a reward" gives no reward; the user turns the blocking off for that app.
- An app that checks whether its ads arrive may ask to turn the blocking off. AndroDos does not hide from it.
- With an older WebView2, frames of other sites and workers in a page do not pass `on_request`.

## Choices

Asked once: "Block ads in apps?", two equal buttons, after the first start's screens, or at the next start for a user from before. Closed without an
answer it is asked again at the next start, and ads show until then. It never comes over a file that Windows opened, an
app that runs or a minimized window, and it goes when a file is opened over it (the first run of beta 16's Setup, 51718800427, showed that it did not). `Settings.BlockAds` (all apps; null: not asked) and `ManagedApp.ShowsAds` (one app
let out). In the program: Settings, "Ads"; and the app's page, "Ads". Command line: `ads block|show` and `ads APP_ID block|show`.

## Law

For a lawyer before the public launch: blocking at the user's choice was held lawful in Germany (BGH, I ZR 154/16,
2018), while I ZR 131/23 (2025) sent back a claim that changing a web page's program is an adaptation of it. AndroDos
changes no app and no page, and refuses requests.

## Checks

- `engine/tests/ad_names_tests.cpp`: the matcher; `ad-names-generate.py --check`: the list is in order.
- `tests/AndroDos.Tests`: which start gets `--block-ads`.
- On Windows, `apps-windows-tests.py`: `ads` (Java) and `ndk_ads` (native): the servers do not exist, `localhost` and what is kept do.
- On Windows, `webview-windows-tests.py`: in the first run a page's request, a frame and a worker's request are refused, by AndroDos's own log; in the
  second run, which does not block, none is.
- On Windows, `ads-windows-tests.py` (ads gate, `diagnose_only=ads`): an app with Google's ad library and Google's test ads (`samples/art-ads`, built by
  `ads-fixture.py`, never published) runs twice. Without the blocking a banner and an ad over the whole window must come; with it none, every request is
  answered with a failure, and the app goes on, starts as fast and ends well. Passed on both (51620463918). Other ad libraries are not tried.

# Blocking in AndroDos: research and plan

24 December 2026, branch `claude/blocking-research`. **The owner approved it the same day**: all five recommendations below, and nine kinds of sites, each with
its own switch (last section); ads are a matter of their own. The owner first left VPN and other ways around open, and later that day added them: **VPN, proxy sites and secure DNS are a kind
like the others**, so what sections E2 and F say of them is built, behind that kind's switch. One change to what follows: the first kind is called "adults" ("מבוגרים", "adultes") everywhere, with no explicit word for its content in the program, its
messages or its documents. In Hebrew, one page: [BLOCKING-PLAN.he.md](BLOCKING-PLAN.he.md). State: stage 1 is written ([ADS.md](ADS.md)).

**M** = measured for this plan. **R** = read in the named source. **C** = read in our own code. **G** = a guess, or known from
experience and not checked. **Nothing here was run on Windows.**

## 1. The plan

| Stage | What | Default | Catches | Does not catch |
|---|---|---|---|---|
| 0. Look first (no beta) | A Windows run of `3ce3d41`, blocking off and on, with a network | - | Whether apps show ads in AndroDos at all, and what changes | - |
| 1. Ads by name (beta) | A list of our own, corrected answers, exceptions per app, a counter | Asked once | Ads of ad networks: banners, full screens, reward videos; ad scripts in pages | Ads from the app's own servers (YouTube, Facebook, Instagram, TikTok, Spotify's sound ads) |
| 2. Adult sites (beta) | Cloudflare's family service answers name lookups; safe search; YouTube restricted | Off | Most adult sites in every app and page | Adult content inside general sites (Reddit, X, Telegram), addresses without a name |
| 3. Apps and lock (beta) | Refuse browsers and chosen apps; the lock is Windows' administrator approval | Off | Installing and opening them in AndroDos | The rest of the PC; a user who is an administrator |
| 4. Sound ads (beta, if the look is good) | Silence while the app itself says that an ad plays | Off, per app, with a warning | The sound of ads in players that say so | The waiting time; players that do not say so |

**Not recommended:** stopping ad components, answering in an ad library's place, anything inside YouTube's app, any hiding from an app.

### Decisions for the owner

1. **Ads: on, off or asked?** Recommended: one question at the first start, with no answer chosen beforehand. It is what he wants, it is the user's
   own choice (what the German court relied on, section H), and a user who said yes knows where to look when an app misbehaves. `3ce3d41` has it on
   without asking.
2. **Drop AdAway's list for a shorter one of our own?** Recommended: yes. It catches more ad networks of apps and breaks fewer apps (A1).
3. **Adult sites: may the names of the sites that apps open go to Cloudflare?** Recommended: yes, off by default, said in plain words beside the
   switch. Without a service only about half of the sites are caught (E1).
4. **The lock: a password of ours, or Windows' administrator approval?** Recommended: Windows'. A password of ours protects little (F3).
5. **Sound ads in Spotify and the like?** Spotify forbids it and may close the user's account (C3). Recommended: only look first (stage 0), then
   perhaps build it, off by default, with that warning.

## A. Ads by name

### A1. Which list

**The names that ad libraries use themselves (M).** `scripts/research/ad-sdk-hosts.py` read the published libraries of 50 ad products (45 could be
downloaded): the adapters Google lists for AdMob mediation and the other well known ones. For 35 networks, the servers named in their libraries against three lists:

| | Every server refused | Some | None |
|---|---|---|---|
| Our 63 domains | 14 | 9 | 12 |
| Our 63 + AdAway's 4,981 names (as in `3ce3d41`) | 16 | 10 | 9 |
| Proposed list | **34** | 1 | 0 |

Missing today, by the libraries' own strings: Unity LevelPlay's new servers (`iads.unity3d.com`, `mediation.unity3d.com`), Pangle in the USA
(`tiktokpangle.us`), BIGO Ads, Yandex, Start.io, LINE, i-mobile, TopOn, TradPlus, AdSurge, and part of Moloco, BidMachine, Digital Turbine, Appodeal,
Appnext, myTarget. Not known: Mintegral and Meta hide their servers' names (our list has them from general knowledge); maio, nend, SuperAwesome, Vpon and Yahoo could not be downloaded.
A server being refused is not yet "no ad appears": that is stage 0's question.

**What the lists break (M).** AdAway's own page of
[problematic apps](https://github.com/AdAway/AdAway/wiki/ProblematicApps) names 31 apps and 51 server names that had to be allowed again:

| List | Apps of that page with a refused name | Which |
|---|---|---|
| AdAway's names as in our file | **13** | Acrobat Reader and Scan, CNN, Fitbit, ClickUp, CBC, Amazon Shopping, insurance apps... |
| Our 63 domains | 4 | Amazon's two apps (`amazon-adsystem.com`), Star Wars Commander (`tapjoy.com`), The CW (`doubleclick.net`) |
| Proposed list | 4 | the same |

The file also holds services that are not ads: fraud checks (`online-metrix.net`, `forter.com`), checks against robots (DataDome, PerimeterX), Disney's
sign-in (`unid.go.com`), Braze-like messaging (MoEngage), feature switches (Split), consent screens (OneTrust, TrustArc). Of 4,981 names 2,577 are among the
million names most asked for ([Cisco Umbrella](https://s3-us-west-1.amazonaws.com/umbrella-static/index.html)); the rest are hardly used.

**What is lost without AdAway (M).** Names among Umbrella's first 100,000 that at least two of AdGuard, EasyList and Peter Lowe's list call ad servers (2,457),
used as a measure only; "weighted" counts a name by 1/rank:

| | Names | Weighted |
|---|---|---|
| 63 domains | 1,167 | 50% |
| 63 + AdAway | 1,550 | 72% |
| Proposed | 1,608 | 67% |

What remains is mostly user matching and measuring between advertisers on web pages, which runs after the ad's own script; the first script is refused (G).

**Recommendation: AdAway's list out, our own list only.** No licence notice of others, no 4,981 names nobody has looked at.

- **Out of the 63:** `bigo.sg`. It is the server of the Bigo Live app itself (`live.`, `setting.`, `appbase-server.bigo.sg` in Umbrella), so the list breaks that app (M).
- **Not in:** `2mdn.net` (video players of CBC and RTV4D need it), `imasdk.googleapis.com` and `dai.google.com` (players wait for them; the ad request itself is
  refused), `fundingchoicesmessages.google.com` (Google's consent screen), `adswizz.com` and `fwmrm.net` (radio and TV streams can run through them), and all analytics.
- **In, from the libraries (47):** iads.unity3d.com mediation.unity3d.com acquire.unity3dusercontent.com ssacdn.com supersonic.com tiktokpangle.us tiktokpangle-b.us
  tiktokpangle-cdn-us.com pangle-b.io init-mp.digitalturbine.com anythinktech.com toponad.com robin-flow.com tradplusad.com appodeal.com appbaqend.com
  blueduckredapple.com everestop.io thecatmachine.com fivecdm.com i-mobile.co.jp ad.mail.ru target.my.com vrvm.com vervegroupinc.net nextgen.verve.net
  startappnetwork.com start.io adsdk.yandex.ru adsmoloco.com inmobicdn.net spadsync.com tapjoyads.com adtilt.com adsurge.com adsbigo.com bigoad.com bigoad.sg
  maxesads.com sonicsads.com mraid.bigo.sg appnext.com appnxt.net prado.co publishers.advertising.a2z.com outbrainimg.com taboolasyndication.com
- **In, for web pages (43),** chosen by us from the companies in [Google's list of ad sources](https://developers.google.com/admob/android/choose-networks)
  and the best known web ad servers; to be looked at once more one by one: indexww.com 360yield.com media.net yieldmo.com sonobi.com onetag-sys.com 1rx.io
  unrulymedia.com postrelease.com ntv.io adingo.jp socdm.com 4dex.io mobfox.com improvedigital.com bidswitch.net lijit.com 33across.com gumgum.com contextweb.com
  kargo.com tribalfusion.com undertone.com adkernel.com admixer.net adroll.com stackadapt.com dotomi.com mgid.com revcontent.com exoclick.com exdynsrv.com
  magsrv.com realsrv.com tsyndicate.com trafficjunky.net jads.co juicyads.com popcash.net hilltopads.net tremorhub.com adcash.com a-ads.com
- **Exceptions, a new part of the list:** a name inside a refused domain that stays (`cmp.inmobi.com`, InMobi's consent screens), and a domain that one app may
  reach (`amazon-adsystem.com` for Amazon's own apps).
- Domains of the 63 that do more than show ads: `tapjoy.com` and `fyber.com` (also keep the coins that a user earned by offers: such a game needs its own
  switch), `taboola.com` and `outbrain.com` (recommended articles, which are the content of some news cards), `googleadservices.com` (a tap on an ad of Google
  Search leads through it). They stay in.

**Our test apps (M).** All 69 pinned files (64 apps) were downloaded and their code searched. Only three name a refused server: NewPipe (one name), Privacy Browser and
URLCheck (they carry block lists of their own). So the list breaks none of them, and **they also cannot show that ads are blocked: none of them carries an ad library.**

### A2. Which answer

**Recommendation: "there is no such name", as now, with two corrections.**

- On a phone the app sees no difference between "no such name" (NXDOMAIN) and "no address" (NODATA): both become `EAI_NODATA`
  ([bionic `getaddrinfo.c`](https://github.com/aosp-mirror/platform_bionic/blob/master/libc/dns/net/getaddrinfo.c), lines 456, 557, 834) (R).
  Pi-hole's remark that "experiments suggest that clients may try to resolve blocked domains more often" with NXDOMAIN
  ([blocking modes](https://docs.pi-hole.net/ftldns/blockingmode/)) is about whole networks. No source compares which breaks fewer apps.
- OkHttp 5.5.1 on a JVM (M): unknown name: 1 lookup, no retry, about 1 ms. `0.0.0.0`: 1 lookup, `ConnectException`, 4 ms here, and it tries to connect.
  **Correction 1:** AndroDos's Java says `EAI_NONAME` ("hostname nor servname provided") where a phone says `EAI_NODATA` ("No address associated with hostname") (C, `gai_exception`). Say what a phone says.
- **Correction 2, web pages.** `3ce3d41` answers 204. In Chromium (`scripts/research/webview-refusals.js`, M):

| Answer | `<script>` | `fetch`, XHR | Frame |
|---|---|---|---|
| Name not found (as on a phone) | error | error | empty, `load` fires |
| 204 (now) | **load** | success, empty | empty, no `load` |
| 403, and an empty page for a frame | error | answer 403 | empty, `load` fires |

  With 204 the page believes that the ad library was loaded, and uses it. Use **403, with an empty page for frames**. Chromium's `--host-resolver-rules` is
  exactly like a phone, but Microsoft says ["For production apps, do not use these flags"](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/webview-features-flags).
- **A gap in pages:** the bridge uses `AddWebResourceRequestedFilter` (C). For frames of other sites and for workers WebView2 has
  [`AddWebResourceRequestedFilterWithRequestSourceKinds`](https://learn.microsoft.com/en-us/microsoft-edge/webview2/reference/win32/icorewebview2_22) (R). Most web ads are such frames. Use it, with a fallback for older runtimes.

### A3. What ad libraries do then

- AdMob: `ERROR_CODE_NETWORK_ERROR` = 2 ([AdRequest](https://developers.google.com/android/reference/com/google/android/gms/ads/AdRequest)). MAX: `NETWORK_ERROR` -1000,
  `NO_NETWORK` -1009, `AD_LOAD_FAILED` -5001 ([MAX](https://support.axon.ai/en/max/android/overview/error-handling)) (R). Unity's and LevelPlay's pages could not be read.
  All of it is the path of a phone without a network, which apps have to handle.
- **Retry storms:** Google warns that loading again from `onAdFailedToLoad` is "strongly discouraged" and must be limited ([native ads](https://developers.google.com/admob/android/native)) (R),
  so some apps do it. Here a refused lookup costs no network. The counter shows it; from about 1,000 lookups a minute answer after a short wait (G).
- **Start screens:** Google tells apps to "start app content if the ad isn't ready" ([app open](https://developers.google.com/admob/android/app-open)) (R). A refusal in about a millisecond
  is better than a time limit. An app that waits only for "ad closed" can hang; that happens on a phone without a network too. The user's switch for the app is the way out.
- **Rewards:** no video, no reward. AndroDos does not pretend that one was seen.
- **An app that asks to turn the blocking off** is not deceived.
- **DNS over HTTPS inside apps:** goes around the list. It needs code of the app's own; Firefox and Chrome have it, and some Asian ad libraries (G). Not chased for ads.

## B. Ads beyond names

**Recommendation: no.**

- **Not starting ad screens** (Blocker's way, which has Android refuse them): the app asked for the screen and gets no "closed" call; a game that waits for it stands still.
  [blocker-catalog](https://github.com/lihenggui/blocker-catalog) (Apache-2.0) itself notes that rewards are lost and recommends blocking only 3,720 of 68,429 described components (M, count of its files).
  Its general rules call "Google Ads" safe and the side effect "Unknown".
- **Answering "no ad" in the library's place** (AdClose's way): replaces code of the app while it runs. AndroDos's rule is no change of an app, and it is what section H's open
  German case is about. AdClose also hides from checks, which is refused here, and is CC BY-NC-SA: not usable.
- With refused names the library itself reports "no ad" to the app, by its own code. The gain beyond that is small.

## C. Sound ads

1. **What apps say.** `android.media.metadata.ADVERTISEMENT` is a field of the support library's
   [`MediaMetadataCompat`](https://developer.android.com/reference/android/support/v4/media/MediaMetadataCompat), now deprecated, not of the public
   [`MediaMetadata`](https://developer.android.com/reference/android/media/MediaMetadata) (R); 0 means not an ad. That Spotify sets it, or a media id beginning `spotify:ad:`, is
   said by one project ([Hushify](https://github.com/adamff-dev/hushify)), and nobody shows it. The long-lived ones do not use it: Ad-Silence and Ad-Free look for the word "Advertisement" (in English)
   in the notification, for Spotify also a title that is just "Spotify", for Deezer a title that is just "Deezer". That is weaker: a song may be called so, and other languages are missed.
2. **Where it goes in AndroDos.** `HostMediaSessionService.Session.setMetadata` sees the field; `pull()` in `art/framework/windows/audio_flinger.cpp` multiplies each
   track by its volume, so a short fade to 0 belongs there. Each app has its own process, so nothing else falls silent. Only the app's own marks, no word lists. End it when the
   mark goes, when the session ends, and in any case after 5 minutes.
3. **The user's account.** Spotify's [guidelines](https://www.spotify.com/us/legal/user-guidelines/) forbid "circumventing or blocking advertisements or creating or distributing tools designed to
   block advertisements" and name suspension or termination (R). The second half is about **us**. In 2019 it was reported that accounts can be closed without warning
   ([TechCrunch](https://techcrunch.com/?p=1780487)). Ad-Free warns of a temporary ban. Whether muting alone was ever punished: not found.
4. **Recommendation:** stage 0 records only whether the field, a media id with `:ad:` and the title appear (no song names in the log). If Spotify or SoundCloud set the mark, build stage 4;
   if not, stop. AndroDos's texts say "players", not "blocks Spotify's ads". **Since 24 December 2026** the app's log says `ANDRODOS_MEDIA_SESSION ad=flag`, `ad=id` or `ad=none` when the mark changes, nothing of what plays; the look needs an account and a player with ads, so the owner's PC.

## D. YouTube and other ads from the content's own servers

- The video ads come from the same servers as the videos, and YouTube has tried ads inside the video itself
  ([AdGuard](https://adguard.com/en/blog/youtube-server-side-ad-insertion.html)) (R). Names cannot tell them apart. In 2024 YouTube announced action against other apps that block ads
  ([9to5Google](https://9to5google.com/2024/04/15/youtube-app-block-ads/)); its [terms](https://www.youtube.com/static?template=terms) forbid to "circumvent, disable, ... or otherwise interfere with any part of the Service".
- **In the app: nothing.** Every known way changes the app or speaks its unofficial interface. **In a page:** the ad servers beside YouTube are refused; ads in the player stay, for getting
  them out means changing YouTube's program in the page, the open question of I ZR 131/23.
- **What can be said honestly:** "Video ads in YouTube stay. YouTube Premium removes them." The same holds for Facebook, Instagram, TikTok, X and for players whose ads are cut into the stream.

## E. Adult sites

### E1. Service or list (M)

`scripts/research/family-dns-compare.py`. "Refused" means that an unfiltered resolver finds the name and the service does not. Sites from [Tranco](https://tranco-list.eu/).

| | Cloudflare | AdGuard | CleanBrowsing adult | CleanBrowsing family | OpenDNS | The two MIT lists |
|---|---|---|---|---|---|---|
| 400 sites with an adult word in the name, top 300,000 | 371 | 367 | 298 | 298 | 371 | 208 |
| 300 sites in both lists, without such a word | 274 | 297 | 294 | 295 | 282 | (all) |
| Of the 3,000 best known sites, refused | 230 | 373 | 213 | 253 | 205 | - |
| Ordinary sites among them | archive.ph and archive.is; pirate film sites | ad and measuring servers, Tinder, Character.AI, Xiaohongshu | vk.ru, rutube.ru, livejournal.com, duckdns.org, rentalcars.com | also reddit, imgur, archive.org, translate.goog | dns.google, two VPN sites | vk.com, blogspot.com, deviantart.com, softonic.com |
| 500 best known .il sites, refused | 3 | 10 | 6 | 6 | 3 | - |
| Of 38 health, dating, LGBT and story sites | 1 (4chan) | 9 (Scarleteen, dating, Durex, AO3) | 3 (Scarleteen, Grindr) | 9 | 2 | - |
| Safe search: Google, Bing, DuckDuckGo | yes | yes | yes | yes | **no** | no |
| YouTube restricted | no | yes, moderate | no | yes | no | no |
| Use in a product | [terms](https://developers.cloudflare.com/1.1.1.1/terms-of-use/): no ban; equipment and internet providers must name Cloudflare | [EULA](https://adguard-dns.io/en/eula.html): closed-source projects need its licence | "for parents, not organizations", slowed ([filters](https://cleanbrowsing.org/filters/)) | same | [Cisco's terms](https://www.opendns.com/consumer-terms), written for the user | MIT |

The 29 of 400 that Cloudflare did not refuse include dead names and ordinary ones: `nflxvideo.net` (Netflix) contains the name of such a site. **So never guess by words in a name.**
Correction to the earlier note: `plex.direct` and `merlincdn.net` are not refused by Cloudflare; they answer 0.0.0.0 everywhere. A real refusal carries `EDE(17): Filtered` in the JSON answer.

**The large free lists do much better than the two MIT lists** (M, 24 December 2026, after the owner asked about AdAway; another random sample of 400 names with an adult word from the top 300,000, 391 of them alive):

| Cloudflare | HaGeZi, adult list, 316,412 names | BlockList Project, adult list, 952,251 | OISD, adult list, 487,090 | StevenBlack, adult list, 64,341 | any of the four |
|---|---|---|---|---|---|
| 365 | 350 | 325 | 316 | 173 | 359 |

Not checked: how many ordinary sites these four refuse, and what each licence allows in a product. "Half the coverage" below is true of the two MIT lists only. A large list can be a second source beside Cloudflare, downloaded and not shipped, if both checks are good.

**Recommendation: Cloudflare for Families alone.** Fewest ordinary sites refused, no licence obstacle found. It has servers in Tel Aviv and Haifa
([status page](https://www.cloudflarestatus.com/)); the delay from Israel could not be measured here. No list of adult names in the product: half the coverage, more mistakes, always old, and such a file in the program is itself unpleasant.
Beside it, a short list by the user of sites always allowed and always refused.

### E2. How

- **Lookups** (Java, native, `android_res_nquery`): while on, the app's names are asked at `family.cloudflare-dns.com` over HTTPS. Not asked there: `localhost`, names without a dot, `.local`, home network names, and the ad list, which goes first.
- **Pages:** WebView2 looks names up itself, so the bridge asks before a page or frame opens, keeps the answer, and refuses.
- **What the user sees:** in place of a page, a page of AndroDos in his language: "This site is blocked by the adult site filter in AndroDos", the site's name, and where to change it.
  In an app: a short message once, and a line on the app's page. A silent failure would look like a fault of AndroDos.
- **Safe search** comes with Cloudflare's answers in lookups. In pages: `YouTube-Restrict: Moderate` as a request header and for YouTube's names `restrictmoderate.youtube.com`, both
  [documented by Google](https://knowledge.workspace.google.com/admin/youtube/control-youtube-content-available-to-users) (R). For Google Search in pages only the name way is
  [documented](https://support.google.com/websearch/answer/186669?hl=en), which WebView2 does not offer: `safe=active` in the address is to be tried. YouTube restricted is a switch of its own: it also hides comments and harmless videos (G).
- **Browsers with their own DNS over HTTPS:** answer Firefox's [`use-application-dns.net`](https://support.mozilla.org/en-US/kb/canary-domain-use-application-dnsnet) with "no such name", as CleanBrowsing does (M); it works only where the user did not turn it on himself.
  With the kind "ways around" on, refuse the names of the known public resolvers (AndroDos's own questions to Cloudflare do not go through this check). Chrome does not run in AndroDos yet, and Firefox was not tried, so this matters later. Stage 3's "no browsers" is the firm answer.
- **When the service does not answer:** refuse, with a message that says so and offers to try again. The other way round, cutting one address off would switch the filter off.
- **Privacy:** Cloudflare says it deletes its resolver's logs within 25 hours and does not keep the user's address, apart from samples of up to 0.05% of traffic ([policy](https://developers.cloudflare.com/1.1.1.1/privacy/public-dns-resolver/)) (R).
  That page speaks of the resolver; it does not repeat it for "Families".

### E3. What it is not

Not a guarantee, and nothing for other programs on the PC. AndroDos should say so and point to what covers the whole computer: in Israel an internet provider must give a subscriber who asks an effective filter
**without extra payment** ([Communications Law, section 4ט(ד)](https://he.wikisource.org/wiki/%D7%97%D7%95%D7%A7_%D7%94%D7%AA%D7%A7%D7%A9%D7%95%D7%A8%D7%AA_(%D7%91%D7%96%D7%A7_%D7%95%D7%A9%D7%99%D7%93%D7%95%D7%A8%D7%99%D7%9D))) (R); Windows has Microsoft Family Safety (F3).

## F. Apps

1. **What an app is, from its manifest** (M, the 64 pinned apps and the F-Droid apps labelled Browser or VPN & Proxy, 154 in all):
   - **Browser** = takes every http address: `VIEW` + `BROWSABLE` + http(s) without a host. Found all 15 web browsers of 19 so labelled (the other 4 are Gemini, Gopher, a kiosk carousel and a reader), and wrongly
     NewPipe and URLCheck. `ApkPresentation.Links` already reads this.
   - **VPN** = a service with `BIND_VPN_SERVICE`: 56 of 73; the other 17 are add-ons, Tor and proxies without it. No false one apart from DuckDuckGo, a browser that has one. VPN apps cannot work in AndroDos anyway (`HostVpnManager` refuses each).
   - **Adult app:** cannot be told from the file. F-Droid's index has no app marked as adult now (0 of 5,169). Only names the user adds. The site filter covers what such apps load.
2. **What it does:** two switches (browsers, apps I choose), off; VPN apps go with the switch of the kind "ways around", off too. Refuse at installation from every source and at opening (also from a link, a notification and another app), with one sentence why. Installed apps are not deleted. A wrongly
   recognised app can be allowed. Better still for a child: "only apps that I allowed", the same check the other way round.
3. **The lock. Recommendation: Windows' administrator approval, no password of ours.** AndroDos is installed for one user, in `%LOCALAPPDATA%`, and its settings are the user's own file (C, INSTALLER.md, `SettingsFile`).
   Whoever uses that account can change the file, install again or run an older version, whatever password we ask. A policy under `HKLM\SOFTWARE\Policies\AndroDos`, written after Windows' own approval window, cannot be changed by a standard account.

| | Password of ours | Windows approval |
|---|---|---|
| Child has a standard account | minutes of searching | holds in AndroDos; not against another program or an old AndroDos |
| Child uses the parent's account, an administrator | minutes of searching | one click on "Yes" |

   Say this in the program, and recommend a child's own Windows account with [Family Safety](https://support.microsoft.com/en-us/family-safety/filter-websites-and-searches-using-microsoft-family-safety): it filters in Edge, blocks other browsers and can limit programs, AndroDos too (R).

## G. What could break, and how it is tested

**The gap today:** 63 of the 64 pinned apps run without a network (only Metrolist has `internet`), and none has an ad library. The existing tests can show that nothing else broke; they cannot show that ads are blocked or that an app with ads survives.

| Layer | Could break | Test |
|---|---|---|
| Names | An app whose service shares a refused domain; ones that hang at start | Comparison run below; `ads`, `ndk_ads`; the 31 names of AdAway's page kept as a check of the list |
| Pages | Pages that wait for an ad script; speed, for every request passes through the bridge | `webview-windows-tests.py`: script error, frame `load`, frame of another site, worker; load time of one page off and on |
| Family DNS | Everything, when the service fails; home devices, hotel networks, company names | Service unreachable, slow, wrong answer; `.local`, a router's address; time of a lookup |
| Browser and app rules | A wanted app is refused | Rule run over the pinned apps, expected: the 2 browsers, NewPipe and URLCheck |
| Lock | The owner locks himself out | Turned off by approval; uninstalling leaves no policy behind |
| Silence | Sound stays off | Mark set, removed, session ended, app killed, 5 minutes |

**The Windows run wanted for stage 0** (not started; for the main session to plan):

1. `apps-windows-tests.py` and `webview-windows-tests.py` as they are at `3ce3d41`.
2. New comparison: each app twice, `--internet` with and without `--block-ads`, same order, a fresh profile. Apps: the 50 of the matrix, Metrolist, and **apps with ads**: Aplin (`com.nagopy.android.aplin`, IzzyOnDroid, Apache-2.0),
   the only app found in F-Droid and IzzyOnDroid that carries Google's ad library (M), and a small test app of our own, built in CI and never published, with Google's library and
   [test ad units](https://developers.google.com/admob/android/test-ads), one each of banner, full screen, reward and app open.
3. Measured: started or not, first frame (ms), memory after 60 seconds, `ANDRODOS_ADS` names and count, lookups per minute, exit, two screenshots.
4. **Passes when:** no app that works with blocking off fails with it on; first frame and memory within 5% (median of three); in the test app the ads appear without and are gone with blocking.
5. First question of all: **do ads appear in AndroDos with blocking off?** Nobody has checked. Google's library [supports devices without Google Play](https://developers.google.com/admob/android/sdk) (R), so probably.
6. On the owner's PC: Spotify, YouTube, one free game with ads, one bank app, WhatsApp, off and on. The bank app is the most important one.

Stages 1 to 4 each go to a beta only after the full Windows gate with the layer off (nothing changed) and on.

## H. Law, terms, privacy

Not legal advice. To be put before a lawyer together with the next change of the legal texts, before the public launch:

- **Germany:** BGH, 19 April 2018, [I ZR 154/16](https://www.lto.de/recht/hintergruende/h/bgh-izr15416-werbeblocker-adblock-plus-nicht-unlauter-whitelisting-wettbewerb): offering an ad blocker is not unfair competition; its use is the decision of the user.
  BGH, 31 July 2025, [I ZR 131/23](https://www.lto.de/recht/nachrichten/n/bgh-izr13123-werbeblocker-urheberrechte-umarbeitungsrechte): sent back to Hamburg; it is not excluded that changing what the browser makes of a page's program touches copyright. No ban.
  AndroDos refuses requests and changes no program: the safer side. How Hamburg decided since: not found.
- **Israel:** no judgment or law on ad blockers was found; that is not proof that there is none.
- **Terms of services** (Spotify, YouTube, C3 and D): they bind users, and us as far as we have accounts there. Hence no advertising of AndroDos with these names.
- **Privacy:** ads: nothing leaves the PC. Adult filter: the names of the sites that apps open go to Cloudflare, abroad, together with the user's IP address; they can say something about health, belief or private life, which Amendment 13 treats as especially sensitive.
  So: off by default, a clear sentence at the switch, a paragraph in the three privacy policies, consent before the first request, nothing kept by us, and no blocked adult names in logs or problem reports. When a parent turns it on for a child, the child's data goes there.
- **Promises:** "helps to block", never "protects your child".
- **Licences:** with AdAway's list out nothing of others remains. Lists of AdGuard, EasyList and others were used for measuring and are not in the product or the repository. Naming Cloudflare in the program is asked of equipment makers; do it. A short mail to the address its page gives
  (resolver@cloudflare.com) before stage 2 settles whether a program like ours may preset it.

## I. Ideas of other projects

Read for ideas; no code taken.

| Project | Idea | Here |
|---|---|---|
| [AdAway](https://github.com/AdAway/AdAway) | Page of apps that a list breaks | The check of our list (A1) |
| [DuckDuckGo](https://github.com/duckduckgo/tracker-blocklists) | Leaves games and browsers out of tracker blocking because it breaks them | Exceptions per app |
| [RethinkDNS](https://github.com/celzero/rethink-app), [TrackerControl](https://github.com/TrackerControl/tracker-control-android) | Show per app what was asked and refused | Counter on the app's page (stage 1) |
| [NetGuard](https://github.com/M66B/NetGuard), RethinkDNS | No network at all for one app | A good small extra for stage 3: AndroDos already starts apps without `--internet`; removes every ad in offline games |
| [BlockAds](https://github.com/pass-with-high-score/blockads-android), [Blokada](https://github.com/blokadaorg/blokada), [Nebulo](https://github.com/Ch4t4r/Nebulo), personalDNSfilter | Local VPN with lists, or an encrypted filtering DNS | Not needed: AndroDos answers the names itself |
| [Blocker](https://github.com/lihenggui/blocker), [AdClose](https://github.com/zjyzip/AdClose) | Stop components, answer in the library's place | No (B) |
| [Ad-Silence](https://github.com/aghontpi/ad-silence), [Ad-Free](https://github.com/abertschi/ad-free), Hushify | Silence during sound ads | Stage 4 |
| AdGuard Content Blocker (not read) | Rules for Samsung's and Yandex's browsers | Those browsers' own interface; not applicable (G) |

## J. Not found out

- Whether ads appear in AndroDos, and everything else that needs Windows (section G).
- What Spotify, SoundCloud and Deezer really send; their apps were not taken from download sites for this.
- The hidden server names of Mintegral and Meta, and the ad servers inside popular closed apps.
- Whether an app exists that hangs because of a missing name; no reliable report was found.
- The delay of the family service from Israel.
- Terms of CleanBrowsing beyond its filter page; the statute text was read in Wikisource, not in the official edition.

## K. Measuring again

`scripts/research/`: `ad-sdk-hosts.py` with `ad-sdks.txt`, `family-dns-compare.py`, `webview-refusals.js`. Ranks: Tranco and Umbrella of 23 and 24 December 2026.

## Kinds the owner asked for (24 December 2026)

The owner said that "adult" here also takes in gambling, dating and violence, and asked for a list of all kinds before anything is built. The names were counted that day; how many ordinary
sites each list refuses, and what its licence allows in a product (UT1 Capitole is CC BY-SA 4.0), is **not checked**. Cloudflare for Families knows only adult and malware: every other kind needs a list.

| Kind | Largest free lists | Coverage | Proposed |
|---|---|---|---|
| Adults | HaGeZi 316,412; Cloudflare | very good | on |
| Gambling | HaGeZi 739,350; UT1 95,194 | good; `winner.co.il` missing | on, Israeli sites added by hand |
| Dating | UT1 10,565 | medium; `loveme.co.il` missing | on, the same |
| Violence, gore | UT1 360; known gore sites are in the adult lists | weak | on, without a promise |
| Drugs | BlockList Project 26,042; UT1 614 | medium | on |
| Fraud, malware, phishing | HaGeZi TIF 871,556 and fake 9,680 | very good | on |
| Ways around (VPN, proxy, DNS over HTTPS) | HaGeZi 15,447; UT1 132,322 | good | on (the owner, added later that day) |
| Sects | UT1 144 | weak | on (the owner) |
| Piracy, torrents | HaGeZi 64,453 | medium | left open (the owner) |
| Social networks, chat | HaGeZi 8,325; UT1 715 and 268 | good | left open (the owner) |
| Games | UT1 33,741 | medium | left open (the owner) |
| Video and music | UT1 3,710 | partial | left open (the owner) |
| Crypto | UT1 1,419 | partial | on (the owner) |

Each kind has its own switch, beside the user's own lists of always allowed and always refused. No free list of **apps** by kind was found: AndroDos needs a short one of its own, and the user's choice.
**Answered on 24 December 2026.** The kinds: adults, gambling, dating, violence, drugs, fraud and malware, sects, crypto. The rest stays open.

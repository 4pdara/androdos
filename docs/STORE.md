# The store

Approved design: `docs/ui/mockups/10-store.html`. Sources now:
**F-Droid** and, since 24 December 2026, **IzzyOnDroid** (`StoreSource` in `Store.cs`), in one list
in which each app is once. No site that repackages or fetches Google Play files without its owner's permission is used.

- **IzzyOnDroid** has F-Droid's index format; its certificate is pinned (3bf0d6ab…, as apt.izzysoft.de publishes it). Its files are
  the developers' own builds. Each source has its own kept list; one that does not answer leaves the other's apps, and the store says which it was.
- **One listing for each app** (`StoreService.OnePerApp`): the same package comes from the source whose key signed the installed app, else the
  one AndroDos was tested with, else one with x86_64 code, else F-Droid. The same name and source code under two package names is one app too.

**Sources decided by the owner on 24 December 2026:** F-Droid, IzzyOnDroid, APKPure and APKMirror, in the one store there is, each app once.
No other store for now (Aptoide, Uptodown and the rest).

**APKMirror (24 December 2026).** The owner has a permission document dated 17 December 2026. Its top part, seen here, allows a catalog in
AndroDos: search and listing (name, icon, version, description) with attribution and a link to the APKMirror page, and download on the user's
request straight from APKMirror to the user's PC; AndroDos may not host, mirror or redistribute APKs, and keeps the signature checks. The rest of the
terms and the signature were not in the picture: **they have to be seen before a release has it.** It names no technical way (API).

**APKPure (24 December 2026).** For apps that APKMirror does not have. The owner says they have its permission in writing and that it
covers everything; the text was not seen here. No official API was given and the site refuses programs (403). **Aurora Store is not used:** it has no approval from Google, using it can
cost the user their Google account, and its code is GPLv3.

## Sites inside the store

`SiteRecord` in `src/AndroDos.Core/SiteStore.cs` is the list: name, home page, domains, search address, and one switch for each site.
**APKPure is on, APKMirror is off** until its whole permission was seen. What is off is shown nowhere: not in the row, not in the
privacy policy (`LegalTexts.PrivacyWith`). Turning one on also means a paragraph in `docs/legal/PRIVACY-POLICY.*.md`; a test asks for it.

- **One row after the results**: "Search 'words' in: APKPure". It stands out when nothing was found. A click opens the site's own search
  for those words in a page of the store (`SiteStoreView`, Microsoft Edge WebView2). Back returns to the results as they were left.
- **AndroDos does not read the pages** and does not fetch anything itself: no scraping, no changed browser name, nothing that gets round a
  check against robots. The user browses; AndroDos takes over at the download. The site is named and the page's address is shown.
- **Written from memory, not confirmed**: the two search addresses, and the domains APKPure's files come from (pureapk.com, winudf.com).
  All are in `SiteRecord`. Only a run on the real sites shows that searching, the checks against robots and downloading work there.
- **What stays inside**: https on the site's own domains. Another site opens in the user's own browser, only after a click. Other schemes,
  windows without a click, permissions (location, camera, notifications), sign-in windows and bad certificates are refused.
  A redirect to another address goes on only until it shows whether it is a file; a page from there is not shown.
- **Files**: .apk, .xapk, .apks and .apkm, by the last ending of a cleaned name. A download without a click in the last 30 seconds asks
  first. The file is kept in `staging\site-…`, shown in the status bar with cancel, then goes to the same page as a file the user
  chose, and is deleted after the installation, a refusal or another file, and at the next start.
- **Where it came from** (`SignerCheck`): the key is compared with the installed app's and with known ones. IzzyOnDroid's files have the
  developers' own keys, so another key is a warning. F-Droid signs most of its apps itself, so another key than its own says nothing.
  With nothing to compare, the page says that the origin could not be checked.
- **Data**: `web\<site>` in the program's folder, apart from the user's browser, with a button that clears it. Nothing is created or
  requested before the click. Nothing of the site runs after its page was left, except until a download ends.
- **Tests**: AndroDos.Tests (addresses, names, folders, keys, switches); windows-smoke.py runs the real WebView2 against a small server on
  the same computer (`--site-output`, `--site-address`, which takes only http://127.0.0.1). No site is contacted.

## F-Droid and IzzyOnDroid

- **Trust** (`src/AndroDos.Core/Store.cs`). `entry.jar` is verified with
  F-Droid's pinned repository certificate (43238d51…); it names
  `index-v2.json` by SHA-256; the index names every APK by size, SHA-256 and
  signer. Each step is checked, an older signed index is refused, and the APK
  then goes through the same verifier and import as any file the user picks.
- **What is offered**: each app's newest version, by its preferred signer,
  without native code or with x86_64 code, for Android 16. About 4,760 of
  5,150 on 21 December 2026.
  An app that has only arm64-v8a code (369 more on 23 December 2026) is
  offered when the installed engine translates it (docs/ARM-TRANSLATION.md),
  and its dialog says that this is experimental. A version with x86_64 code
  comes before a newer one without. An app that has only 32-bit ARM code is
  offered in the same way when the engine says that it translates that too.
- **"רק אפליקציות שנבדקו"** (on by default) shows apps whose package and signer
  are in the compatibility list. "נבדק ועובד" is said only of the exact version
  tested; a newer one says "גרסה קודמת נבדקה".
- **Network**: nothing before the user's first click in the store. Then the
  indexes (about 40 MB) at most once a day, on entering the store or by
  themselves (see Updates), and icons of the cards shown. Search is local. A server error (F-Droid
  answers "502 Bad Gateway" now and then) or a broken connection is tried
  again twice, after 2 and 6 seconds; then the user is told which of them it was.
- **Updates** of installed apps: same package and signer, higher version, on
  the user's click; an app installed from a file is included when the signer is
  the same. They are told outside the store too
  (`MainWindow.StoreUpdates.cs`): a number beside "חנות", "עדכון זמין" on the
  app and "עדכן לגרסה…" in its menu; "עדכן הכל" in the store asks once for all.
  For this the indexes are fetched once a day while AndroDos is open, only if a
  kept catalog exists (the store was opened once), "Automatic updates" is on and
  Windows does not call the connection metered; after a failure again four hours
  later. Apps that only a site offers (APKPure) are not checked.
- **Progress**: a download shows on the app's own button, at the top of the
  store and in the status bar of every screen, with cancel; more apps wait in
  a queue.
- **Texts**: an app's name and summary in the language of AndroDos where F-Droid has
  them, else in English. The kept catalog has all three languages, so a change of the
  language needs no request; a catalog that beta 11 kept gets them at the next daily refresh.
- F-Droid's anti-features are shown in the language of AndroDos before installing, with the
  license and whether the app asks for the network.
- **Tests**: AndroDos.Tests (F-Droid's real signed entry, changed parts, index
  rules, downloads, one listing for each app over two sources); windows-smoke.py renders the page (light, dark) and
  installs an app from the real F-Droid with the CLI's `store` commands,
  which are the same code.

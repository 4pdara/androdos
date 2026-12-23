# The store

Approved design: `docs/ui/mockups/10-store.html`. Source now: **F-Droid**
only. APKMirror waits for its written permission; no site that repackages or
fetches Google Play files is used.

**Next source, asked by the owner on 24 December 2026: APKPure.** The owner says they have its permission in writing and that it
covers everything; the text was not seen here. No official API was given and the site refuses programs (403), so the first form is the site
itself inside the store, where the user browses and AndroDos takes over at the download. Unofficial clients and ways round its bot check are not used. A file from it needs, besides a valid signature, a
comparison with the app's known signing key where there is one. **Aurora Store is not used:** it has no approval from Google, using it can
cost the user their Google account, and its code is GPLv3.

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
  comes before a newer one without.
- **"רק אפליקציות שנבדקו"** (on by default) shows apps whose package and signer
  are in the compatibility list. "נבדק ועובד" is said only of the exact version
  tested; a newer one says "גרסה קודמת נבדקה".
- **Network**: nothing before the user's first click in the store. Then the
  index (about 25 MB compressed) at most once a day, on entering the store,
  and icons of the cards shown. Search is local. A server error (F-Droid
  answers "502 Bad Gateway" now and then) or a broken connection is tried
  again twice, after 2 and 6 seconds; then the user is told which of them it was.
- **Updates** of installed apps: same package and signer, higher version, on
  the user's click.
- **Progress**: a download shows on the app's own button, at the top of the
  store and in the status bar of every screen, with cancel; more apps wait in
  a queue.
- **Texts**: an app's name and summary in the language of AndroDos where F-Droid has
  them, else in English. The kept catalog has all three languages, so a change of the
  language needs no request; a catalog that beta 11 kept gets them at the next daily refresh.
- F-Droid's anti-features are shown in the language of AndroDos before installing, with the
  license and whether the app asks for the network.
- **Tests**: AndroDos.Tests (F-Droid's real signed entry, changed parts, index
  rules, downloads); windows-smoke.py renders the page (light, dark) and
  installs an app from the real F-Droid with the CLI's `store` commands,
  which are the same code.

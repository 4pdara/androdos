# Evozi APK Downloader and APKCube as a store source (research, 21 December 2026)

Asked by the owner on 21 December 2026: can the manager's store use
apps.evozi.com/apk-downloader or apkcube.com, do their files match Google
Play and APKMirror, and are the sites safe. Draft; the legal part needs the
lawyer (AGENTS.md: third-party content).

## What the sites are

- **Evozi APK Downloader no longer downloads anything.** Its page script says
  "The old download API is gone; the package name is handed over to
  apkcube.com, which mints the actual download link", and the button opens
  `https://apkcube.com/apk-downloader?url=<package>`. The page carries
  Google AdSense and Adcash ads (`acscdn.com/script/aclib.js`, a pop-under
  network), and spells its button "DownIoad" with a capital I (a common way
  past ad blockers' text rules).
- **Same operator.** Evozi's structured data lists apkcube.com in `sameAs`
  and calls APKCube "our full app catalog ... by the same team"; both domains
  use the same Cloudflare name servers (NORM, VERA). evozi.com registered
  2011-04-04, apkcube.com 2017-11-25 (RDAP, Verisign). The operator's legal
  name, country and address were not found: apkcube.com's terms, docs and
  pricing pages answer 403 (Cloudflare challenge) to scripts.
- **APKCube** says it fetches free apps from Google Play, keeps older
  versions (APK, XAPK, OBB), verifies signatures before publishing, refuses
  paid apps, and has a DMCA page. It also offers developer uploads
  (`/console/uploads`).

## The API (the only acceptable way to integrate)

`https://apkcube.com/api/v1/openapi.json` (allowed by robots.txt; OpenAPI
3.1, "APKCube API" 1.0.0):

- Search (`GET /apps`, 1 credit), versions (`GET /apps/{pkg}/versions`, 1),
  full record (5), signing history (`GET /apps/{pkg}/signing`, 5), security
  record with checksum, scan verdict, signers and permissions (5), lookup by
  certificate fingerprint (5), and `POST /apps/{pkg}/download`: a
  short-lived signed URL (10 credits). On-demand variants: "every language,
  32-bit ARM, universal, an Android version or a device" (5).
- Every call is paid: an account key (`Authorization: Bearer akc_...`,
  created at /account/api, credit price not readable) or keyless x402
  payments in USDC on Base or Solana at $0.01 a credit, so about $0.10 a
  download. A keyless call answers 402 with a quote (checked).
- Downloads are refused for taken-down apps, paid apps and "listings under
  the operator's rating bar"; metadata "is scraped, so a version here can
  trail the store".

Scraping the free web page instead of the API would mean getting past
Cloudflare's bot challenge: not done and not proposed.

## Reputation (automated checks only)

- urlscan.io: 11 public scans of apkcube.com and 1 of apps.evozi.com in
  December 2026, none with a malicious verdict.
- Gridinsoft 86/100, Scam Detector 80.4 ("innocuous, though somewhat
  suspicious"), Google Safe Browsing clean per sur.ly; one x402 payment
  grader gives the API endpoint grade C. No Reddit or other community reports
  were found. VirusTotal was not queried (needs an account).

## Signatures: same as Google Play and APKMirror?

Not verified yet. The test: download one app from APKCube in a browser on
the owner's PC and compare its signer SHA-256 (apksigner or the manager's
own ApkVerifier) with the developer's published fingerprint and with
APKMirror's for the same version. Signal (org.thoughtcrime.securesms)
publishes its fingerprint at signal.org/android/apk, so it is the first
candidate. Whatever the source, the manager already verifies every APK and
bundle (ApkVerifier, one signer for all splits), so a file with a different
signer than the installed app is refused at update time.

## Legal (for the lawyer)

- Google Play Terms (17 November 2026): the content licence is "for your
  personal, non-commercial use only"; users may not "redistribute ...
  transmit ... any Content to any third party" except as authorised. APKCube
  takes files from Google Play and hands them to others; that is APKCube's
  exposure, but a product that builds a store on it would rely on and
  promote that redistribution. Developers' copyright in their APKs is the
  same question as for APKMirror, where the owner's earlier decision is
  "after written permission".
- APKCube's own API terms (commercial use, embedding in a third-party
  application, reselling or proxying) could not be read.
- x402 crypto payments would make AndroDos a paying customer per download;
  an account plan would need the operator's identity and invoices.

## Recommendation

Do not build APKCube or Evozi into the store now. If the owner wants it as
a source: get APKCube's terms and written permission for use in AndroDos
(as with APKMirror), the operator's legal identity, and the lawyer's view;
then use only the official API, verify every file's signer and SHA-256
locally, prefer x86_64 builds, and show the source on the app's page.
F-Droid stays first.

Sources: apps.evozi.com/apk-downloader (page and script, fetched 21 December
2026); apkcube.com/robots.txt and /api/v1/openapi.json; RDAP
rdap.verisign.com; urlscan.io search API; gridinsoft.com/online-virus-scanner/url/apkcube-com;
scam-detector.com/validator/apkcube-com-review; sur.ly/i/apkcube.com;
lumierepaycheck.org/sellers/apkcube.com; play.google.com/about/play-terms.

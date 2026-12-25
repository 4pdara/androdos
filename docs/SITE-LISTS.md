# Lists of sites per kind: measured and recommended

Research for [SITES.md](SITES.md), which says what was built of it.

24 December 2026. **M** = measured today, **R** = read in the linked source, **G** = guess or general knowledge. Not legal advice; every licence line needs the lawyer's yes. "Refused" uses only `name == site or site.endswith('.'+name)`. Ranks: Tranco's 1,000,000 (23 December): its first 3,000 sites and its first 500 .il sites (1,452 .il sites in all).
"Free lists" below means lists whose licence lets a closed product ship them. 
## 1. Recommendation

| Kind | Source | How it reaches the PC | Quality |
|---|---|---|---|
| adults | Cloudflare for Families (decided) | lookup | **also refuses many drug and gore sites, see 2** |
| gambling | HaGeZi Gambling mini + our hand list; the six free lists as shipped fallback | the PC downloads HaGeZi; fallback in the product | good; fallback alone finds 29% as much |
| dating | ShadowWhisperer Dating + hand list | in the product | good for known sites |
| violence | ShadowWhisperer Shock + hand list | in the product | **weak: about 100 names, gore only** |
| drugs | hand list only | in the product | **weak**; Cloudflare for Families does more |
| fraud and malware | Cloudflare `security.cloudflare-dns.com`, already inside Families; optional: HaGeZi Fake | lookup; the PC downloads | phishing good, malware partial, fake shops nothing without the list |
| sects | **none; leave the switch out** | - | the only list found is not defensible |
| crypto | ShadowWhisperer Cryptocurrency + hand list, minus a few names | in the product | medium |
| ways around | jpgpi250 DoH + ShadowWhisperer DNS and Tunnels + reflect4 + hand list, minus exceptions | in the product | DoH and VPN good, proxies medium, Tor half |

## 2. Findings that change the design

1. **Switches cannot be fully separate (M).** Cloudflare for Families refuses 20 of the 21 drug names and 9 of the 13 gore names of our hand lists, and 41% of the living names in UT1's drug list.
   With "adults" on and "drugs" off, those sites stay refused. It also refuses norml.org (law reform) and ale-yarok.org.il (an Israeli political party). It does not refuse gambling, dating, crypto or VPN hand names (0 of 93).
   Its answer (`EDE 17`) does not say which kind it was, so the page shown to the user must not claim one. Say it at the switch.
2. **Malware is marked `EDE(16): Censored`, not 17 (M).** 17 came for adults, drugs and gore; 16 for nearly all phishing and malware. Code that looks for 17 only will take a malware refusal for a dead site. Accept both.
3. **AndroDos's own servers are on every DoH list (M):** `cloudflare-dns.com` covers `family.` and `security.`. AndroDos's own client must not pass through the list. Apps asking for these names should still be refused, or they go around our lists.
   If the two cannot be told apart, except exactly `family.cloudflare-dns.com` and `security.cloudflare-dns.com` (longest name wins), never `cloudflare-dns.com`, which is unfiltered.
4. **Trap (M):** the BlockList Project's malware and abuse files hold `www.com`. Removing `www.` from it leaves `com`, which refuses every .com site. Never strip to a name without a dot.

## 3. Licences

| Source | Exact licence, as its own file says (R) | (a) ship it, or hashes of it | (b) the user's PC downloads it |
|---|---|---|---|
| [ShadowWhisperer](https://raw.githubusercontent.com/ShadowWhisperer/BlockLists/master/LICENSE) | Unlicense: "free and unencumbered software released into the public domain" | **yes** | yes |
| [StevenBlack](https://raw.githubusercontent.com/StevenBlack/hosts/master/license.txt), [Sinfonietta](https://raw.githubusercontent.com/Sinfonietta/hostfiles/master/LICENSE), [hostsVN](https://raw.githubusercontent.com/bigdargon/hostsVN/master/LICENSE), [alexsannikov](https://raw.githubusercontent.com/alexsannikov/adguardhome-filters/master/LICENSE), [NoCoin](https://raw.githubusercontent.com/hoshsadiq/adblock-nocoin-list/master/LICENSE) | MIT: "copyright notice and this permission notice shall be included in all copies" | **yes**, with their notices | yes |
| [ACMA list by Wu](https://raw.githubusercontent.com/elliotwutingfeng/ACMA-blocked-gambling-websites/main/LICENSE) | BSD 3-Clause | **yes**, with the notice | yes |
| [jpgpi250 DoH](https://raw.githubusercontent.com/jpgpi250/piholemanual/refs/heads/master/DOH/DOHadb.txt), [reflect4](https://raw.githubusercontent.com/clsfo/reflect4-blocklist/refs/heads/main/LICENSE) | CC0 (jpgpi250 in the file's head: "commercial and non-commercial purpose without any limitations"; no licence file) | **yes** | yes |
| [BlockList Project](https://raw.githubusercontent.com/blocklistproject/Lists/master/LICENSE) | Unlicense; the lists' own heads say MIT | drugs: yes. **gambling: no** | same doubt |
| [HaGeZi](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/LICENSE), [OISD](https://raw.githubusercontent.com/sjhgvr/oisd/main/LICENSE), [ScamSniffer](https://raw.githubusercontent.com/scamsniffer/scam-database/main/LICENSE), [dibdot](https://raw.githubusercontent.com/dibdot/DoH-IP-blocklists/master/LICENSE) | GPL-3.0 | not under "all rights reserved" | yes, probably |
| UT1 Capitole (`LICENSE.pdf` in [the archive](https://dsi.ut-capitole.fr/blacklists/download/blacklists.tar.gz)) | CC BY-SA 4.0 | not under "all rights reserved" | yes |
| [Sefinek](https://raw.githubusercontent.com/sefinek/Sefinek-Blocklist-Collection/main/LICENSE) | CC BY-NC-ND 4.0 | no | no (non-commercial) |
| [Phishing Army](https://phishing.army/license/) | none of its own; "does not grant ... any rights belonging to the independent upstream data providers" | no | unclear |

- **GPL (R):** whoever passes the list or a version made from it on must give it under the GPL, with the licence, the changes and the plain list, "[not add any further restrictions ... through your own app, product, or customer terms](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/FAQ.md)";
  "No exceptions". Sorted hashes are a version made from it (G). A separate GPL file beside a closed program can be an "aggregate" (section 5), but our user terms would have to exclude it. A lawyer's question.
- **Download by the PC (G):** then we pass nothing on, and section 9 lets anyone receive a copy. Two catches (R): HaGeZi asks products to "fetch them once on your side and hand them out from there", so many users fetching daily goes against his wish;
  and his disclaimer binds whoever downloads. Alternative: a public repository of ours with the unchanged list and its GPL licence, from which AndroDos downloads. Handing out is then GPL-conform for that file.
- **CC BY-SA (R):** name the source, link the licence, say what was changed, give a derived file under BY-SA too, and no "Effective Technological Measures" that restrict it. Possible as a separate file with its own terms, not worth it here.
- **BlockList Project gambling is HaGeZi's GPL list:** [its own configuration](https://raw.githubusercontent.com/blocklistproject/Lists/master/config/lists.yml) names HaGeZi's file as a source (R); 87% of its names are in HaGeZi's, 201,887 of them in no other list compared (M). Its Unlicense cannot give away what is not its own.
- jpgpi250 (CC0) holds 1,356 of dibdot's 1,382 GPL names (M). Who took from whom is not known.

## 4. Per kind (M unless marked)

"Alive" = share of 300 random names with an address. "Hand" = names of our hand list found.
### Gambling
| List | Names | Updated | Alive | 3,000 / .il 500 | First 100,000 | Hand (25) |
|---|---|---|---|---|---|---|
| [HaGeZi full](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/gambling-onlydomains.txt) / [medium](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/gambling.medium-onlydomains.txt) / [**mini**](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/gambling.mini-onlydomains.txt) | 739,338 / 118,720 / **77,780** | today | 92 / 91 / 94% | 38 / 1 | 1,115 each | 22 |
| [BlockList Project](https://blocklistproject.github.io/Lists/gambling.txt) | 342,623 | 20 July | 87% | 37 / 1 | 991 | 22 |
| UT1 gambling | 95,180 | 21 Dec | 77% | 24 / 1 | 647 | - |
| **Six free lists together** ([ShadowWhisperer](https://raw.githubusercontent.com/ShadowWhisperer/BlockLists/master/Lists/Gambling), [StevenBlack](https://raw.githubusercontent.com/StevenBlack/hosts/master/alternates/gambling-only/hosts), Sinfonietta, [hostsVN](https://raw.githubusercontent.com/bigdargon/hostsVN/master/extensions/gambling/hosts), alexsannikov, ACMA) | 77,870 | Dec | 74-86% | 14 / 1 | 324 | 21 |

- Mini loses nothing that matters: 7,829 of the full list's 7,837 names in Tranco's million. The one .il hit is pais.co.il, the state lottery: right, but the owner should know that it is refused.
- **Ordinary sites refused wrongly, HaGeZi, first 10,000:** mundodeportivo.com (newspaper), 365scores.com, flashscore.fr, aiscore.com (scores), sportinglife.com, attheraces.com, netkeiba.com (sports and racing news), forebet.com (forecasts), 37games.com (games), pump.fun (crypto). Make these exceptions.
- UT1 adds sofascore.com. The free lists, first 20,000: monsterinsights.com (a WordPress tool), sportradar.com, livescore.in, covers.com, actionnetwork.com, forebet.com, playtika.com, mgmresorts.com. arfshl's list refuses all of pages.dev: do not use.
- StevenBlack and Sinfonietta have 128 and 109 names only as `www.`: strip it. **Missed Israeli:** winner.co.il, lottosheli.co.il, lottonet.co.il.
### Dating
| List | Names | Updated | Alive | 3,000 / .il 500 | First 100,000 | Hand (25) |
|---|---|---|---|---|---|---|
| [**ShadowWhisperer**](https://raw.githubusercontent.com/ShadowWhisperer/BlockLists/master/Lists/Dating) | 1,466 | 16 Dec | 94% | 2 / 0 | 70, no ordinary site seen | 8 |
| UT1 dating | 10,564 | 21 Dec | 74% | 11 / 0 | 221 | - |

- UT1 refuses wrongly: eventbrite.com, list-manage.com (Mailchimp's links), meetup.com, mashable.com, and lower down timeout.com, odnoklassniki.ru, theknot.com, brides.com, commondreams.org, imvu.com, asexuality.org. Not usable without cleaning.
- **Missed Israeli (11):** loveme, lov, loveclick, makirim, lovecity, capiyot, atraf (.co.il and .com), dosidate, shlish, kesher. Also missed: sawyouatsinai.com, jswipeapp.com, gotinder.com, grindr.com, feeld.co, ashleymadison.com.
### Violence: weak, say so
- [**ShadowWhisperer Shock**](https://raw.githubusercontent.com/ShadowWhisperer/BlockLists/master/Lists/Shock): 99 names, 25 October, 68% alive; 0 / 0 hits, 3 in the first 100,000, none wrong. Many of its names are shock pictures of the "adults" sort. Hand list: 8 of 13.
- UT1 "violence" is only a link to its "agressif": 267 names without IP addresses, mostly racist sites of the 2000s. It refuses splcenter.org and nizkor.org (**organisations against hatred and Holocaust denial**) and newgrounds.com (games). Do not use.
- No list holds fights, weapons or incitement; such material sits in Telegram, X and YouTube, which no name list touches. Name the switch after what it does, e.g. "sites of gore and shocking pictures". No plain Israeli site was found.
### Drugs: weak
- [BlockList Project](https://blocklistproject.github.io/Lists/drugs.txt): 26,029 names (1,363 only as `www.`), 6 July, **22% alive**; 0 / 0; hand list 7 of 21. Of its 19 hits in the first 100,000 about half are wrong: drugs.com, rxlist.com (medicine information), parkinson.org, shop-apotheke.com, apodiscounter.de, drugstore.com (pharmacies), dietdoctor.com, talktofrank.com (**Britain's drug advice for the young**), diary.ru.
- UT1 "drogue": 447 names, 76% alive; refuses drugs.gov.uk, parkinson.org, asam.org, release.org.uk and other help and research bodies.
- So: hand list alone. Left out on purpose: advice and harm-reduction sites (erowid.org, bluelight.org) and Israeli medical-cannabis news. No Israeli shop could be confirmed; the trade runs in Telegram (G).
### Fraud and malware
300 living names from each source; how many each refuses:

| | Cloudflare 1.1.1.2 (same in Families) | Quad9 | either | HaGeZi TIF full (871,543) | TIF mini (124,959) |
|---|---|---|---|---|---|
| Phishing (OpenPhish, PhishTank) | **219** | 121 | 267 | 84 | 81 |
| Malware (URLhaus) | 68 | 118 | 138 | 144 | 144 |
| Fake shops (ShadowWhisperer Scam) | 0 | 1 | 1 | 279, holds that list | 6 |
| Fake shops and traps (HaGeZi Fake) | 1 | 4 | 4 | 297, holds that list | 297 |
| Crypto phishing (MetaMask) | 15 | 81 | 89 | 152 | 4 |
| Refused of the 3,000 / .il 500 | 11 / 0 | 5 / 0 | | 7 / 0 | 7 / 0 |

- Wrong ones of Cloudflare: archive.ph, archive.is, sotwe.com. TIF refuses whole hosts and tools: plesk.page, glitch.me, sa.com, za.com, polyfill.io, staticfile.org, ulm.ac.id.
- **Cloudflare alone is enough for a first version, with an honest text:** "known phishing and malware", not "fraud". With "adults" on it is already there; with only this switch on, ask `security.cloudflare-dns.com`.
- For fake shops: [HaGeZi Fake](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/fake-onlydomains.txt), 9,668 names, today, 94% alive, 0 / 0 hits, 2 in the first 100,000; GPL, so by download only. Quad9 as a second service would give the visited names to one more company.
- Not usable: ShadowWhisperer Scam (free, but refuses talent.com, xoom.com, edreams.com, villagevoice.com, rvc.ac.uk) and Malware (all of amplifyapp.com; guard.io); BlockList Project malware (55 of the 3,000, among them aws.com, surveymonkey.com, ddns.net),
  phishing (**ono.ac.il**, trustpilot.com; 34% alive) and fraud (bitcoin.org, g2a.com; 25% alive); OISD big (158 of the 3,000: an ad list).
- **No hand list:** such names live for days. No list of names by the Israel Securities Authority was found, only single warnings.
### Sects: do not offer it
- The one list found is UT1 "sect": 143 names, 21 December, 74% alive, 0 / 0 hits, no .il site. Made by Fabrice Prigent, Université Toulouse Capitole, and contributors; its [page](https://dsi.ut-capitole.fr/blacklists/) says only "Sect", **no standard and no reasons** (R).
- It mixes movements with their critics and with research (lisamcpherson.org, religioustolerance.org, cesnur.org, relinfo.ch), and holds Buddhist centres, yoga groups and nndb.com. jw.org stands in a separate file of one name.
- France, where it comes from, gave such lists up: a circular of 27 May 2005 told offices to avoid them, and the state's own body publishes none "[afin d'éviter de stigmatiser](https://questions.assemblee-nationale.fr/dyn/13/questions/QANR5L13QE50831.pdf)" (R).
- Israel: calling a group a sect has been argued in court as defamation, with [different results](https://www.ynet.co.il/economy/article/5460512) (R; there the word itself was held true, but the case went to judgment). A label shown by our program would be our publication (G). The user's own "always refused" list does the job without our naming anyone.
### Crypto
- **Meaning proposed:** exchanges, wallets, coin prices and coin news; places to buy or hold coins. **Not** cryptojacking: mining scripts are malware and belong to "fraud and malware". NoCoin (MIT, 312 names, March 2025, 48% alive) is too old to add.
- [**ShadowWhisperer Cryptocurrency**](https://raw.githubusercontent.com/ShadowWhisperer/BlockLists/master/Lists/Cryptocurrency): 1,286 names, 11 December, 74% alive; 7 / 0, all of them crypto; 137 in the first 100,000; hand list 9 of 24. BlockList Project is a copy (1,272 the same, from July). UT1 "bitcoin": 1,394, much the same.
- Except: kiwifarms.net, joyreactor.cc (not crypto), etoro.com, iqoption.com, instaforex.com (general trading), chainalysis.com, and servers inside other apps: infura.io, publicnode.com, walletconnect.com.
- **Missed Israeli (5):** bitsofgold, bit2c, coinbox, bitcoinchange, cryptojungle (.co.il). Also bybit.com, bitget.com, gate.com, mexc.com, ledger.com, trezor.io, phantom.com, uniswap.org, gemini.com.
### Ways around
Coverage of names chosen from general knowledge (a few are dead; part of ShadowWhisperer's list had been seen before). Our hand list was then made mainly of what the free lists miss, so its gain is no independent proof.

| | Names | VPN (35) | Proxy sites (26) | DoH servers (28) | Tor, I2P (18) | 3,000 / .il 500 |
|---|---|---|---|---|---|---|
| [HaGeZi all](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/doh-vpn-proxy-bypass-onlydomains.txt) (GPL, today) | 15,434 | 30 | 22 | 28 | 9 | 14 / 0 |
| [HaGeZi DoH only](https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/doh-onlydomains.txt) (GPL) | 3,585 | 0 | 0 | 28 | 0 | 3 / 0 |
| [jpgpi250 DoH](https://raw.githubusercontent.com/jpgpi250/piholemanual/refs/heads/master/DOH/DOHadb.txt) (CC0, 23 Dec) | 4,193 | 0 | 0 | 28 | 0 | 3 / 0 |
| [ShadowWhisperer Tunnels](https://raw.githubusercontent.com/ShadowWhisperer/BlockLists/master/Lists/Tunnels) (free, 14 Dec) | 1,030 | 26 | 15 | 2 | 9 | 11 / 0 |
| UT1 vpn / redirector (BY-SA) | 6,040 / 109,792 | 22 / 25 | 3 / 19 | 2 / 2 | 0 / 9 | 5 / 10 (0) |
| **Free lists together / with our hand list** | 5,544 | 26 / **33** | 16 / **20** | 28 / **28** | 9 / **11** | 18 / 0 |

- **Exceptions the free lists need:** checkpoint.com (**Check Point's whole site**), adguard.com, spaceship.com (sells domains), switch.ch, iij.jp, moph.go.th, restena.lu, dyne.org, domain.name, dnspod.com, sslip.io.
- **Company networks, the owner's choice:** fortinet.net, zpath.net, zscalertwo.net, gpcloudservice.com, twingate.com, tailscale.com, openvpn.net, wireguard.com, talk2m.com. Refusing them can cut an app off from the user's workplace. I would except them: they lead to a company, not around a filter.
- **dns.google** is on every DoH list. Apps that use it normally fall back to the ordinary lookup (G). `translate.goog` is on none; it can open other sites, but refusing it breaks Google's page translation: leave it, and say so.
- Cloud and CDN hosts asked about (cloudfront.net, akamaized.net, fastly.net, workers.dev, github.io and others) and the Windows names tried: no whole one is refused; only single hosts under cloudfront.net and b-cdn.net. UT1 redirector refuses name.com and radiofarda.com, UT1 vpn salesforceliveagent.com and savefrom.net.
- **Leave dynamic DNS out:** those lists refuse duckdns.org, no-ip.com, dyndns.org, synology.me and myfritz.net (home servers and cameras), UT1's even aliyuncs.com (Alibaba's cloud), others charter.com (an internet provider).
- **What names cannot do:** an app with a resolver's address in it (1.1.1.1, 8.8.8.8, 9.9.9.9) asks no name. That needs refusing connections to those addresses, apart from AndroDos's own (G). VPN apps cannot work in AndroDos anyway ([BLOCKING-PLAN.md](BLOCKING-PLAN.md), section F).

## 5. Size and false matches as sorted 64-bit hashes (M)

| List | Names | File | Chance of a false match per lookup (5 suffixes) |
|---|---|---|---|
| Gambling, HaGeZi mini / six free lists | 77,780 / 76,237 | 608 / 596 KB | 2 in 10^14 |
| Dating / violence / crypto | 1,465 / 99 / 1,280 | 11 / 1 / 10 KB | below 10^-15 |
| Ways around, free lists | 5,016 | 39 KB | 1 in 10^15 |
| Fraud, only if wanted: HaGeZi TIF full | 871,494 | 6.8 MB | 2 in 10^13 |

All 1,002,372 names and parents of Tranco were asked of each file: **0 false matches** and no collision inside a file. 32-bit hashes gave 16 to 209 in the large files: do not use them. Hashes hardly compress. Real false matches come only from an entry that is itself a
shared ending. Check each update against the [Public Suffix List](https://publicsuffix.org/list/public_suffix_list.dat): HaGeZi gambling holds bet.ar and bet.br (meant so), TIF 65 hosting domains, the ways-around lists eth.link and vpnplus.to; the other lists above none.

## 6. Limits

Our own names are in `art/windows/sites/names`: 127 names, each with an address on that day and evidence of what it is. None for sects and fraud.

Not checked: the ordinary sites below the ranks named; whether "wrong" hits have a reason unknown to me (judged by reading, no site was opened for it); answers from Israel (asked from this server only); Quad9's terms (page gone); GitHub's rules on many PCs downloading;
what an app does when dns.google is refused. The lists already hold some of the names used for testing (marked where known), so Cloudflare and the lists are not compared on equal terms. Hand lists are a first pick, not complete.

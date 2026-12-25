#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Makes art/windows/ads/ad_names.inc, the domains of ad servers that apps do not
find while ads are blocked (docs/ADS.md).

  ad-names-generate.py           make it
  ad-names-generate.py --check   the committed file is this script's

The list is AndroDos's own (docs/BLOCKING-PLAN.md, A1): whole domains that serve
ads. No name of another project's list is copied into it. A name inside a domain
is refused too, unless it is one of KEPT.
"""
import re, sys
from pathlib import Path

OUT = Path(__file__).resolve().parents[1] / 'art/windows/ads/ad_names.inc'
# The best known ad servers of apps and pages.
KNOWN = '''
doubleclick.net googlesyndication.com googleadservices.com googletagservices.com adservice.google.com admob.com applovin.com
applvn.com unityads.unity3d.com vungle.com liftoff.io chartboost.com inmobi.com ironsrc.com ironsrc.mobi supersonicads.com
mopub.com adcolony.com smaato.net startappservice.com startapp.com amazon-adsystem.com mintegral.com mintegral.net rayjump.com
pangle.io pangleglobal.com pangolin-sdk-toutiao.com criteo.com criteo.net taboola.com outbrain.com fyber.com inner-active.mobi
bidmachine.io an.facebook.com moloco.com yandexadexchange.net adnxs.com adsrvr.org rubiconproject.com pubmatic.com openx.net
casalemedia.com smartadserver.com adform.net 3lift.com sharethrough.com teads.tv pubnative.net verve.com mobilefuse.com ogury.io
adsterra.com propellerads.com popads.net kidoz.net tapjoy.com hyprmx.com presage.io adtelligent.com loopme.me
'''.split()
# Named by the ad networks' own published libraries (scripts/research/ad-sdk-hosts.py).
LIBRARIES = '''
iads.unity3d.com mediation.unity3d.com acquire.unity3dusercontent.com ssacdn.com supersonic.com tiktokpangle.us tiktokpangle-b.us
tiktokpangle-cdn-us.com pangle-b.io init-mp.digitalturbine.com anythinktech.com toponad.com robin-flow.com tradplusad.com
appodeal.com appbaqend.com blueduckredapple.com everestop.io thecatmachine.com fivecdm.com i-mobile.co.jp ad.mail.ru target.my.com
vrvm.com vervegroupinc.net nextgen.verve.net startappnetwork.com start.io adsdk.yandex.ru adsmoloco.com inmobicdn.net spadsync.com
tapjoyads.com adtilt.com adsurge.com adsbigo.com bigoad.com bigoad.sg maxesads.com sonicsads.com mraid.bigo.sg appnext.com
appnxt.net prado.co publishers.advertising.a2z.com outbrainimg.com taboolasyndication.com
'''.split()
# Ad servers of web pages.
PAGES = '''
indexww.com 360yield.com media.net yieldmo.com sonobi.com onetag-sys.com 1rx.io unrulymedia.com postrelease.com ntv.io adingo.jp
socdm.com 4dex.io mobfox.com improvedigital.com bidswitch.net lijit.com 33across.com gumgum.com contextweb.com kargo.com
tribalfusion.com undertone.com adkernel.com admixer.net adroll.com stackadapt.com dotomi.com mgid.com revcontent.com exoclick.com
exdynsrv.com magsrv.com realsrv.com tsyndicate.com trafficjunky.net jads.co juicyads.com popcash.net hilltopads.net tremorhub.com
adcash.com a-ads.com
'''.split()
# Inside a domain above, and not an ad: InMobi's screens that ask for consent.
KEPT = ['cmp.inmobi.com']
# Never to be refused: what apps need, and what broke in others' lists (docs/BLOCKING-PLAN.md, A1).
FINE = '''
www.googleapis.com fcm.googleapis.com youtubei.googleapis.com i.ytimg.com lh3.googleusercontent.com www.google.com play.google.com accounts.google.com
mtalk.google.com graph.facebook.com www.facebook.com unity3d.com cdp.cloud.unity3d.com config.uca.cloud.unity3d.com live.bigo.sg setting.bigo.sg s0.2mdn.net
imasdk.googleapis.com dai.google.com fundingchoicesmessages.google.com app.adjust.com api2.branch.io dpm.demdex.net t.co firebaseinstallations.googleapis.com
app-measurement.com api.onesignal.com sdk.iad-01.braze.com www.yandex.ru mail.ru my.com www.tiktok.com bit.ly
'''.split()
NAME = re.compile(r'^(?=.{4,253}$)([a-z0-9_]([a-z0-9_-]{0,61}[a-z0-9_])?\.)+[a-z][a-z0-9-]{1,62}$')


def inside(name, domains):
    parts = name.split('.')
    return any('.'.join(parts[i:]) in domains for i in range(len(parts)))


def made():
    every = KNOWN + LIBRARIES + PAGES
    domains = set(every)
    assert len(every) == len(domains), 'twice: %s' % sorted(d for d in domains if every.count(d) > 1)
    assert all(NAME.match(d) for d in every + KEPT), 'a domain is not in order'
    assert not [d for d in domains if inside(d.split('.', 1)[1], domains)], 'a domain inside another one'
    assert all(inside(k, domains) and k not in domains for k in KEPT), 'KEPT holds a name that nothing refuses'
    assert not [f for f in FINE if inside(f, domains)], 'refused: %s' % [f for f in FINE if inside(f, domains)]
    lines = ['// Made by scripts/ad-names-generate.py; not changed by hand (docs/ADS.md).']
    for name, values in (('kAdDomains', domains), ('kKeptNames', KEPT)):
        lines += ['constexpr const char* %s[]={' % name] + ['    "%s",' % v for v in sorted(values)] + ['};']
    return '\n'.join(lines) + '\n', len(domains)


if __name__ == '__main__':
    if sys.argv[1:] not in ([], ['--check']):
        raise SystemExit(__doc__)
    text, count = made()
    if sys.argv[1:]:
        assert OUT.read_text(encoding='utf-8') == text, 'the committed list is not this script\'s: make it again'
    else:
        OUT.write_text(text, encoding='utf-8', newline='\n')
    print('ok:', count, 'domains')

#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Makes art/windows/ads/ad_names.inc, the names of ad servers that apps do not
find while ads are blocked (docs/ADS.md).

  ad-names-generate.py adaway-hosts.txt    make it from a downloaded list
  ad-names-generate.py --check             the committed file is in order

Two parts: DOMAINS below, whole domains that serve ads and nothing else (a name
in them is blocked too), and the names of AdAway's default blocklist (CC BY 3.0,
https://adaway.org/hosts.txt), each for itself, without those of KEPT: services
that count visits, open links or send messages, whose loss breaks an app and
removes no ad.
"""
import hashlib, re, sys
from pathlib import Path

OUT = Path(__file__).resolve().parents[1] / 'art/windows/ads/ad_names.inc'
DOMAINS = '''
doubleclick.net googlesyndication.com googleadservices.com googletagservices.com adservice.google.com admob.com
applovin.com applvn.com unityads.unity3d.com vungle.com liftoff.io chartboost.com inmobi.com ironsrc.com ironsrc.mobi supersonicads.com
mopub.com adcolony.com smaato.net startappservice.com startapp.com amazon-adsystem.com mintegral.com mintegral.net rayjump.com
pangle.io pangleglobal.com pangolin-sdk-toutiao.com criteo.com criteo.net taboola.com outbrain.com fyber.com inner-active.mobi
bidmachine.io an.facebook.com moloco.com yandexadexchange.net bigo.sg adnxs.com adsrvr.org rubiconproject.com pubmatic.com openx.net
casalemedia.com smartadserver.com adform.net 3lift.com sharethrough.com teads.tv pubnative.net verve.com mobilefuse.com ogury.io
adsterra.com propellerads.com popads.net kidoz.net tapjoy.com hyprmx.com presage.io adtelligent.com loopme.me
'''.split()
KEPT = '''
appsflyer.com adjust.com branch.io app.link braze.com braze.eu appboy.com swrve.com marketo.com marketo.net omtrdc.net demdex.net
2o7.net crashlytics.com firebase.io segment.com segment.io mixpanel.com amplitude.com newrelic.com nr-data.net localytics.com
urbanairship.com onesignal.com leanplum.com kochava.com singular.net tealiumiq.com amazonaws.com akadns.net edgekey.net edgesuite.net
cloud.unity3d.com akamaized.net cloudfront.net optimizely.com launchdarkly.com bugsnag.com sentry.io hockeyapp.net appcenter.ms
'''.split()
NAME = re.compile(r'^(?=.{4,253}$)([a-z0-9_]([a-z0-9_-]{0,61}[a-z0-9_])?\.)+[a-z][a-z0-9-]{1,62}$')


def inside(name, domains):
    parts = name.split('.')
    return any('.'.join(parts[i:]) in domains for i in range(len(parts)))


def make(source):
    data = Path(source).read_bytes()
    text = data.decode('utf-8')
    if 'CC Attribution 3.0' not in text[:1200]:
        raise SystemExit('Not AdAway\'s list, or its licence changed: read it first')
    domains, kept = set(DOMAINS), set(KEPT)
    if domains & kept or not all(NAME.match(d) for d in domains | kept):
        raise SystemExit('A domain of this script is not in order')
    names = set()
    for line in text.splitlines():
        parts = line.split('#', 1)[0].split()
        if len(parts) == 2 and parts[0] in ('127.0.0.1', '0.0.0.0') and parts[1] != 'localhost':
            name = parts[1].lower().rstrip('.')
            if NAME.match(name) and not inside(name, domains) and not inside(name, kept):
                names.add(name)
    if not 3000 < len(names) < 40000:
        raise SystemExit('%d names: the list changed its form' % len(names))
    lines = ['// Made by scripts/ad-names-generate.py; not changed by hand (docs/ADS.md).',
             '// kAdNames: from AdAway\'s default blocklist by Kicelo, Dominik Schuermann and contributors,',
             '// https://adaway.org/hosts.txt, licensed CC BY 3.0 (https://creativecommons.org/licenses/by/3.0/).',
             '// Changed: names without an address, sorted, without those of the services listed as KEPT and of kAdDomains.',
             '// Source SHA-256: ' + hashlib.sha256(data).hexdigest(),
             'constexpr const char* kAdDomains[]={']
    lines += ['    "%s",' % d for d in sorted(domains)] + ['};', 'constexpr const char* kAdNames[]={']
    lines += ['    "%s",' % n for n in sorted(names)] + ['};', '']
    OUT.write_text('\n'.join(lines), encoding='utf-8', newline='\n')
    print(len(domains), 'domains,', len(names), 'names')


def check():
    text = OUT.read_text(encoding='utf-8')
    first, second = text.split('constexpr const char* kAdNames[]={')
    domains, names = (re.findall(r'^    "([^"]+)",$', part, re.M) for part in (first, second))
    assert domains == sorted(set(DOMAINS)), 'the domains are not those of this script: make the file again'
    assert names == sorted(set(names)) and all(NAME.match(n) for n in names), 'names out of order'
    assert not any(inside(n, set(DOMAINS)) or inside(n, set(KEPT)) for n in names), 'a name that is not to be there'
    assert 'CC BY 3.0' in first and 'adaway.org' in first, 'the source and its licence are not named'
    for fine in ('www.googleapis.com', 'fcm.googleapis.com', 'youtubei.googleapis.com', 'i.ytimg.com', 'lh3.googleusercontent.com', 'www.google.com',
                 'graph.facebook.com', 'play.google.com', 'accounts.google.com', 'mtalk.google.com'):
        assert fine not in names and not inside(fine, set(DOMAINS)), fine
    print('ok:', len(domains), 'domains,', len(names), 'names')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    check() if sys.argv[1] == '--check' else make(sys.argv[1])

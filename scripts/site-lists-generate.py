#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Makes art/windows/sites/sites.bin, the names of the sites that a user can have
blocked, by kind (docs/SITES.md), from lists whose licence lets AndroDos carry
them and our own names in art/windows/sites/names. site_lists.hpp reads it.

  site-lists-generate.py --fetch     fetch the lists anew and write the file, its record and the notices
  site-lists-generate.py --check     the file is what its record says, and what must hold of it does (no network)

A list that is not to be carried (GPL, CC BY-SA, non-commercial) does not belong here: docs/SITES.md."""
import argparse, bisect, datetime, hashlib, json, re, struct, urllib.request
from pathlib import Path

FOLDER = Path(__file__).resolve().parents[1] / 'art/windows/sites'
# In the order of Kind in site_lists.hpp. Adults and fraud are asked of a service, and sects have no list that can be answered for.
KINDS = ['adults', 'gambling', 'dating', 'violence', 'drugs', 'fraud', 'sects', 'crypto', 'around']
GITHUB = 'https://raw.githubusercontent.com/'
SHADOW = GITHUB + 'ShadowWhisperer/BlockLists/master/'
SOURCES = [
    # kind, name, list, its licence, the licence's file
    ('gambling', 'ShadowWhisperer Gambling', SHADOW + 'Lists/Gambling', 'Unlicense', SHADOW + 'LICENSE'),
    ('gambling', 'StevenBlack gambling', GITHUB + 'StevenBlack/hosts/master/alternates/gambling-only/hosts', 'MIT', GITHUB + 'StevenBlack/hosts/master/license.txt'),
    ('gambling', 'Sinfonietta gambling', GITHUB + 'Sinfonietta/hostfiles/master/gambling-hosts', 'MIT', GITHUB + 'Sinfonietta/hostfiles/master/LICENSE'),
    ('gambling', 'hostsVN gambling', GITHUB + 'bigdargon/hostsVN/master/extensions/gambling/hosts', 'MIT', GITHUB + 'bigdargon/hostsVN/master/LICENSE'),
    ('gambling', 'alexsannikov gambling', GITHUB + 'alexsannikov/adguardhome-filters/master/gambling.txt', 'MIT', GITHUB + 'alexsannikov/adguardhome-filters/master/LICENSE'),
    ('gambling', 'ACMA blocked gambling websites', GITHUB + 'elliotwutingfeng/ACMA-blocked-gambling-websites/main/urls-pihole.txt', 'BSD-3-Clause', GITHUB + 'elliotwutingfeng/ACMA-blocked-gambling-websites/main/LICENSE'),
    ('dating', 'ShadowWhisperer Dating', SHADOW + 'Lists/Dating', 'Unlicense', SHADOW + 'LICENSE'),
    ('violence', 'ShadowWhisperer Shock', SHADOW + 'Lists/Shock', 'Unlicense', SHADOW + 'LICENSE'),
    ('crypto', 'ShadowWhisperer Cryptocurrency', SHADOW + 'Lists/Cryptocurrency', 'Unlicense', SHADOW + 'LICENSE'),
    ('around', 'jpgpi250 DoH', GITHUB + 'jpgpi250/piholemanual/refs/heads/master/DOH/DOHadb.txt', 'CC0-1.0', None),
    ('around', 'ShadowWhisperer DNS', SHADOW + 'Lists/DNS', 'Unlicense', SHADOW + 'LICENSE'),
    ('around', 'ShadowWhisperer Tunnels', SHADOW + 'Lists/Tunnels', 'Unlicense', SHADOW + 'LICENSE'),
    ('around', 'reflect4 proxies', GITHUB + 'clsfo/reflect4-blocklist/refs/heads/main/reflect4_domains.txt', 'CC0-1.0', None),
]
SUFFIXES = 'https://publicsuffix.org/list/public_suffix_list.dat'  # what others register names under: never one entry
NAME = re.compile(r'(?=.{4,253}$)([a-z0-9_]([a-z0-9_-]{0,61}[a-z0-9_])?\.)+[a-z][a-z0-9-]{1,62}')
# A person needs these whatever is blocked; a list that names one is wrong, or has changed.
FINE = ('google.com www.google.com accounts.google.com googleapis.com play.google.com youtube.com gstatic.com android.com wikipedia.org github.com githubusercontent.com microsoft.com '
        'windows.com windowsupdate.com live.com office.com bing.com apple.com icloud.com amazon.com amazonaws.com cloudfront.net akamaized.net fastly.net workers.dev pages.dev github.io '
        'cloudflare.com whatsapp.com whatsapp.net telegram.org t.me signal.org facebook.com fbcdn.net instagram.com x.com twimg.com tiktok.com reddit.com spotify.com scdn.co netflix.com '
        'zoom.us waze.com moovitapp.com gov.il org.il co.il ac.il btl.gov.il health.gov.il police.gov.il bankhapoalim.co.il leumi.co.il bankleumi.co.il discountbank.co.il mizrahi-tefahot.co.il '
        'isracard.co.il cal-online.co.il max.co.il paypal.com ynet.co.il mako.co.il walla.co.il haaretz.co.il kan.org.il sport5.co.il one.co.il clalit.co.il maccabi4u.co.il meuhedet.co.il leumit.co.il '
        'eran.org.il natal.org.il duckdns.org synology.me myfritz.net f-droid.org microg.org mozilla.org duckduckgo.com translate.goog drugs.com talktofrank.com erowid.org '
        'checkpoint.com adguard.com fortinet.net tailscale.com eventbrite.com meetup.com 365scores.com sofascore.com etoro.com splcenter.org').split()
MUST = {'gambling': 'winner.co.il pais.co.il 888.com bet365.com www.pokerstars.com', 'dating': 'loveme.co.il jdate.com tinder.com', 'violence': 'bestgore.com', 'drugs': 'zamnesia.com',
        'crypto': 'bit2c.co.il binance.com coinbase.com', 'around': 'nordvpn.com hola.org dns.google cloudflare-dns.com getlantern.org'}


def number(name):
    """As number() in site_lists.hpp."""
    mask, h = 2 ** 64 - 1, 0xcbf29ce484222325
    for c in name.encode():
        h = ((h ^ c) * 0x100000001b3) & mask
    h ^= h >> 33
    h = h * 0xff51afd7ed558ccd & mask
    return h ^ h >> 33


def fetch(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'site-lists-generate'}), timeout=120) as response:
        return response.read()


def names_in(text):
    out = set()
    for line in text.splitlines():
        line = line.split('#')[0].strip().lower()
        if not line or line[0] in '![':
            continue
        name = re.sub(r'^\|\|', '', line.split()[-1])
        name = re.sub(r'^https?://', '', name.split('^')[0]).split('/')[0].split(':')[0].removeprefix('*.').strip('.')
        # "www." says nothing, but "www.com" is a name of its own: without it every .com would be refused.
        if name.startswith('www.') and '.' in name[4:]:
            name = name[4:]
        if NAME.fullmatch(name):
            out.add(name)
    return out


def own(kind):
    path = FOLDER / 'names' / (kind + '.txt')
    lines = [l.split('#')[0].strip() for l in path.read_text(encoding='utf-8').splitlines()] if path.exists() else []
    added, kept = {l for l in lines if l and l[0] != '!'}, {l[1:] for l in lines if l.startswith('!')}
    wrong = [n for n in added | kept if not NAME.fullmatch(n)] + sorted(added & kept)
    if wrong:
        raise ValueError('%s: not names: %r' % (path.name, wrong))
    return added, kept


def without_children(names):
    """A name in a listed domain adds nothing."""
    return {n for n in names if not any(n[i + 1:] in names for i in range(len(n)) if n[i] == '.')}


def pack(numbers):
    return b'ADSITES1' + struct.pack('<I', len(KINDS)) + b''.join(struct.pack('<I', len(numbers[k])) for k in KINDS) + b''.join(struct.pack('<%dQ' % len(numbers[k]), *numbers[k]) for k in KINDS)


def unpack(data):
    count = struct.unpack_from('<I', data, 8)[0]
    if data[:8] != b'ADSITES1' or count != len(KINDS):
        raise ValueError('Not the file')
    at, out = 12 + 4 * count, {}
    for i, kind in enumerate(KINDS):
        n = struct.unpack_from('<I', data, 12 + 4 * i)[0]
        out[kind] = struct.unpack_from('<%dQ' % n, data, at)
        at += 8 * n
    if at != len(data):
        raise ValueError('The file is cut, or has more in it')
    return out


def finds(numbers, name):
    while True:
        wanted = number(name)
        at = bisect.bisect_left(numbers, wanted)
        if at < len(numbers) and numbers[at] == wanted:
            return True
        if '.' not in name:
            return False
        name = name.split('.', 1)[1]


def check():
    data, record = (FOLDER / 'sites.bin').read_bytes(), json.loads((FOLDER / 'sites.lock.json').read_text(encoding='utf-8'))
    wrong = []
    if hashlib.sha256(data).hexdigest() != record['sha256']:
        wrong.append('sites.bin is not the file of its record')
    if [s[:4] for s in SOURCES] != [(s['kind'], s['name'], s['url'], s['license']) for s in record['sources']]:
        wrong.append('The record is of other lists: --fetch')
    numbers = unpack(data)
    for kind in KINDS:
        if list(numbers[kind]) != sorted(set(numbers[kind])) or len(numbers[kind]) != record['names'][kind]:
            wrong.append(kind + ': not in order')
        wrong += ['%s refuses %s' % (kind, n) for n in FINE if finds(numbers[kind], n)]
        wrong += ['%s misses %s' % (kind, n) for n in MUST.get(kind, '').split() if not finds(numbers[kind], n)]
        added, kept = own(kind)
        wrong += ['%s misses our own %s' % (kind, n) for n in sorted(added) if not finds(numbers[kind], n)]
        wrong += ['%s refuses %s, which is to be kept' % (kind, n) for n in sorted(kept) if finds(numbers[kind], n)]
    if wrong:
        raise SystemExit('\n'.join(wrong))
    print('ok: ' + ', '.join('%s %d' % (k, len(numbers[k])) for k in KINDS))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    group = p.add_mutually_exclusive_group(required=True)
    group.add_argument('--fetch', action='store_true')
    group.add_argument('--check', action='store_true')
    a = p.parse_args()
    if a.fetch:
        suffixes = {l.strip().lstrip('*.!') for l in fetch(SUFFIXES).decode('utf-8').splitlines() if l.strip() and not l.startswith('//')}
        if len(suffixes) < 5000 or 'co.il' not in suffixes:
            raise ValueError('Not the public suffix list')
        names, sources, notices, left = {k: set() for k in KINDS}, [], [], set()
        for kind, name, url, license_, text in SOURCES:
            data = fetch(url)
            found = names_in(data.decode('utf-8', 'replace'))
            if len(found) < 40:
                raise ValueError('%s: only %d names' % (name, len(found)))
            left |= found & suffixes
            names[kind] |= found - suffixes
            sources.append({'kind': kind, 'name': name, 'url': url, 'license': license_, 'license_url': text, 'sha256': hashlib.sha256(data).hexdigest(), 'names': len(found)})
            if text and license_ != 'Unlicense':
                notices.append('%s\n%s\n\n%s\n' % (name, url, fetch(text).decode('utf-8').strip()))
        for kind in KINDS:
            added, kept = own(kind)
            names[kind] = without_children((names[kind] - kept) | added)
        data = pack({k: sorted({number(n) for n in names[k]}) for k in KINDS})
        (FOLDER / 'sites.bin').write_bytes(data)
        (FOLDER / 'NOTICE.site-lists.txt').write_text('The numbers in AndroDos\'s file of blocked sites were made from these lists, among others that are in the public domain.\n\n'
                                                      + ('\n' + '-' * 78 + '\n\n').join(notices), encoding='utf-8')
        record = {'fetched': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%d'), 'sha256': hashlib.sha256(data).hexdigest(), 'bytes': len(data),
                  'names': {k: len({number(n) for n in names[k]}) for k in KINDS}, 'left_out_public_suffixes': sorted(left), 'sources': sources}
        (FOLDER / 'sites.lock.json').write_text(json.dumps(record, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    check()


if __name__ == '__main__':
    main()

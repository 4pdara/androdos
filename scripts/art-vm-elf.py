#!/usr/bin/env python3
"""Fail-closed ELF hardening metadata checks for one trusted Linux x64 DSO.

Caller runs LC_ALL=C readelf --wide --program-headers --dynamic ONE_DSO and
checks readelf's exit status before calling verify(stdout, source_name).
This particular readelf output cannot establish ELF machine/class, code safety,
or memory safety; x64 and source trust remain separate caller prerequisites.
"""
import argparse
import json
import re

_HEX = re.compile(r'0x[0-9a-fA-F]+\Z')
_PROGRAM_COUNT = re.compile(r'There are ([0-9]+) program headers, starting at offset ([0-9]+)\Z')
_DYNAMIC_COUNT = re.compile(r'Dynamic section at offset (0x[0-9a-fA-F]+) contains ([0-9]+) entries:\Z')
_DYNAMIC_ROW = re.compile(r'\s*(0x[0-9a-fA-F]+)\s+\(([^()\s]+)\)\s*(.*?)\s*\Z')
_TAGS = {'NULL': 0, 'TEXTREL': 22, 'BIND_NOW': 24, 'FLAGS': 30, 'FLAGS_1': 0x6ffffffb}


def _require(value, message):
    if not value:
        raise ValueError('ELF metadata: ' + message)


def _number(token):
    _require(bool(_HEX.fullmatch(token)), 'malformed hexadecimal program-header field')
    value = int(token, 16)
    _require(value <= 0xffffffffffffffff, 'program-header field exceeds ELF64 range')
    return value


def _flags(value, *, flags1=False):
    if flags1:
        _require(value.startswith('Flags: '), 'malformed FLAGS_1 evidence')
        value = value[len('Flags: '):]
    tokens = value.split()
    _require(tokens and all(re.fullmatch(r'[A-Z][A-Z0-9_]*', x) for x in tokens),
             'malformed dynamic flags evidence')
    _require(len(tokens) == len(set(tokens)), 'duplicate dynamic flag')
    return set(tokens)


def verify(text, file_name):
    """Return explicit verified booleans; raise ValueError on unsafe/bad evidence.

    This parses GNU readelf's English wide output for exactly one DYN object.
    It checks metadata only. It does not execute readelf or open the named file.
    """
    _require(isinstance(file_name, str) and 0 < len(file_name) <= 4096 and '\0' not in file_name,
             'invalid source name')
    _require(isinstance(text, str) and 0 < len(text) <= 16 * 1024 * 1024 and '\0' not in text,
             'missing, oversize or malformed readelf text')
    lines = text.splitlines()
    _require(len(lines) <= 100000, 'readelf line budget exceeded')
    _require(not any(re.match(r'\s*(?:readelf|llvm-readelf):', x) for x in lines),
             'readelf emitted a warning/error')
    types = [x.strip() for x in lines if x.startswith('Elf file type is ')]
    _require(types == ['Elf file type is DYN (Shared object file)'], 'exactly one DYN object required')
    _require(not any(x.startswith('File:') for x in lines), 'multi-file readelf output is not accepted')
    counts = [_PROGRAM_COUNT.fullmatch(x.strip()) for x in lines]
    counts = [x for x in counts if x]
    _require(len(counts) == 1, 'missing/duplicate program-header count')
    expected = int(counts[0].group(1))
    _require(1 <= expected <= 1024, 'invalid program-header count')
    headings = [i for i, line in enumerate(lines) if line.strip() == 'Program Headers:']
    _require(len(headings) == 1, 'missing/duplicate program-header table')
    index = headings[0] + 1
    _require(index < len(lines) and lines[index].split() ==
             ['Type', 'Offset', 'VirtAddr', 'PhysAddr', 'FileSiz', 'MemSiz', 'Flg', 'Align'],
             'missing/malformed wide program-header columns')
    headers = []
    index += 1
    while index < len(lines) and lines[index].strip():
        row = lines[index].split()
        _require(len(row) >= 7 and re.fullmatch(r'[A-Z][A-Z0-9_.+-]*', row[0]),
                 'malformed wide program-header row')
        numbers = [_number(x) for x in row[1:6]]
        alignment = _number(row[-1])
        flags = ''.join(row[6:-1])
        _require(re.fullmatch(r'R?W?E?', flags) is not None, 'invalid program-header permission flags')
        _require(alignment in (0, 1) or alignment & (alignment - 1) == 0,
                 'invalid program-header alignment')
        headers.append({'type': row[0], 'offset': numbers[0], 'virtual_address': numbers[1],
                        'file_size': numbers[3], 'memory_size': numbers[4], 'flags': flags})
        index += 1
    _require(len(headers) == expected, 'truncated/inconsistent program-header table')
    loads = [x for x in headers if x['type'] == 'LOAD']
    _require(loads and all(x['flags'] and x['memory_size'] >= x['file_size'] for x in loads),
             'missing/malformed LOAD evidence')
    _require(not any('W' in x['flags'] and 'E' in x['flags'] for x in loads), 'writable-executable LOAD')
    stacks = [x for x in headers if x['type'] == 'GNU_STACK']
    _require(len(stacks) == 1, 'exactly one GNU_STACK required')
    _require(stacks[0]['flags'] == 'RW', 'GNU_STACK must be RW without execute permission')
    relro = [x for x in headers if x['type'] == 'GNU_RELRO']
    _require(len(relro) == 1 and relro[0]['memory_size'] > 0 and 'E' not in relro[0]['flags'],
             'missing/duplicate/malformed GNU_RELRO')
    dynamic_headers = [x for x in headers if x['type'] == 'DYNAMIC']
    _require(len(dynamic_headers) == 1, 'exactly one DYNAMIC program header required')
    dynamic_sections = [(i, _DYNAMIC_COUNT.fullmatch(x.strip())) for i, x in enumerate(lines)]
    dynamic_sections = [(i, match) for i, match in dynamic_sections if match]
    _require(len(dynamic_sections) == 1, 'missing/duplicate dynamic table')
    index, dynamic_count = dynamic_sections[0]
    _require(int(dynamic_count.group(1), 16) == dynamic_headers[0]['offset'],
             'dynamic section/program-header offsets disagree')
    count = int(dynamic_count.group(2))
    _require(1 <= count <= 65536, 'invalid dynamic entry count')
    _require(dynamic_headers[0]['file_size'] >= count * 16 and
             dynamic_headers[0]['memory_size'] >= dynamic_headers[0]['file_size'],
             'dynamic entries exceed DYNAMIC segment bounds')
    index += 1
    _require(index < len(lines) and lines[index].split() == ['Tag', 'Type', 'Name/Value'],
             'missing/malformed dynamic columns')
    dynamic = []
    index += 1
    while index < len(lines) and lines[index].strip():
        match = _DYNAMIC_ROW.fullmatch(lines[index])
        _require(match is not None, 'malformed dynamic row')
        value = int(match.group(1), 16)
        _require(value <= 0xffffffffffffffff, 'dynamic tag exceeds ELF64 range')
        tag, contents = match.group(2), match.group(3)
        if tag in _TAGS:
            _require(value == _TAGS[tag], 'dynamic tag name/value mismatch')
        elif value in _TAGS.values():
            _require(False, 'critical dynamic tag has an unexpected name')
        dynamic.append((tag, contents))
        index += 1
    _require(len(dynamic) == count and dynamic[-1] == ('NULL', '0x0') and
             sum(tag == 'NULL' for tag, _ in dynamic) == 1, 'truncated/malformed dynamic table')
    _require(not any(tag == 'TEXTREL' for tag, _ in dynamic), 'TEXTREL dynamic tag')
    now = False
    seen = set()
    for tag, contents in dynamic:
        if tag in ('FLAGS', 'FLAGS_1', 'BIND_NOW'):
            _require(tag not in seen, 'duplicate critical dynamic tag')
            seen.add(tag)
            if tag == 'BIND_NOW':
                _require(contents in ('', '0x0'), 'malformed BIND_NOW evidence')
                now = True
            else:
                flags = _flags(contents, flags1=tag == 'FLAGS_1')
                _require('TEXTREL' not in flags, 'TEXTREL dynamic flag')
                now = now or ('NOW' in flags if tag == 'FLAGS_1' else 'BIND_NOW' in flags)
    _require(now, 'missing immediate-binding NOW evidence')
    return {'file': file_name, 'elf_type_dyn': True, 'gnu_stack_present': True,
            'stack_read_write': True, 'stack_non_executable': True, 'gnu_relro': True,
            'bind_now': True, 'no_textrel': True, 'no_writable_executable_loads': True,
            'program_headers_checked': len(headers), 'load_segments_checked': len(loads),
            'metadata_only': True}


_BASELINE = '''Elf file type is DYN (Shared object file)
Entry point 0x0
There are 5 program headers, starting at offset 64

Program Headers:
  Type           Offset VirtAddr PhysAddr FileSiz MemSiz Flg Align
  LOAD           0x0000 0x0000 0x0000 0x1000 0x1000 R E 0x1000
  LOAD           0x1000 0x1000 0x1000 0x1000 0x2000 RW  0x1000
  DYNAMIC        0x1800 0x1800 0x1800 0x0040 0x0040 RW  0x8
  GNU_STACK      0x0000 0x0000 0x0000 0x0000 0x0000 RW  0x10
  GNU_RELRO      0x1000 0x1000 0x1000 0x1000 0x1000 R   0x1

 Section to Segment mapping:
  Segment Sections...
   00 .text
   01 .data .bss
   02 .dynamic
   03
   04 .data

Dynamic section at offset 0x1800 contains 3 entries:
  Tag        Type                         Name/Value
 0x000000000000001e (FLAGS)              BIND_NOW
 0x000000006ffffffb (FLAGS_1)            Flags: NOW
 0x0000000000000000 (NULL)               0x0
'''


def self_test():
    verify(_BASELINE, 'valid.so')
    cases = {
        'missing-evidence': '',
        'missing-stack': _BASELINE.replace('  GNU_STACK ', '  NOTE      '),
        'executable-stack': _BASELINE.replace('0x0000 0x0000 RW  0x10', '0x0000 0x0000 RWE 0x10'),
        'missing-stack-read': _BASELINE.replace('0x0000 0x0000 RW  0x10', '0x0000 0x0000 W   0x10'),
        'duplicate-stack': _BASELINE.replace('  GNU_RELRO', '  GNU_STACK'),
        'missing-relro': _BASELINE.replace('  GNU_RELRO ', '  NOTE      '),
        'wx-load': _BASELINE.replace('0x1000 0x1000 R E', '0x1000 0x1000 RWE'),
        'no-now': _BASELINE.replace('BIND_NOW', 'STATIC_TLS').replace('Flags: NOW', 'Flags: NODELETE'),
        'textrel-tag': _BASELINE.replace('0x000000000000001e (FLAGS)              BIND_NOW',
                                          '0x0000000000000016 (TEXTREL)            0x0'),
        'textrel-flag': _BASELINE.replace('BIND_NOW\n', 'BIND_NOW TEXTREL\n'),
        'malformed-program-row': _BASELINE.replace('0x0040 0x0040 RW', 'INVALID 0x0040 RW'),
        'malformed-program-flags': _BASELINE.replace('R E 0x1000', 'R X 0x1000'),
        'truncated-program-count': _BASELINE.replace('There are 5 ', 'There are 6 '),
        'malformed-dynamic-flags': _BASELINE.replace('Flags: NOW', 'unknown: NOW'),
        'truncated-dynamic': _BASELINE.replace(' 0x0000000000000000 (NULL)               0x0\n', ''),
        'dynamic-tag-mismatch': _BASELINE.replace('0x000000006ffffffb (FLAGS_1)', '0x0000000000000001 (FLAGS_1)'),
        'undersize-dynamic': _BASELINE.replace('0x0040 0x0040 RW', '0x0010 0x0010 RW'),
        'readelf-warning': _BASELINE + '\nreadelf: Warning: malformed input\n',
        'multiple-objects': _BASELINE + _BASELINE,
    }
    for label, text in cases.items():
        try:
            verify(text, label + '.so')
        except ValueError:
            continue
        raise AssertionError('Unsafe/malformed baseline was accepted: ' + label)
    for replacement in (' 0x0000000000000018 (BIND_NOW)            0x0',
                        ' 0x000000000000001e (FLAGS)              BIND_NOW',
                        ' 0x000000006ffffffb (FLAGS_1)            Flags: NOW'):
        # Each alternative must independently satisfy binding, not piggyback on FLAGS_1.
        one = _BASELINE[:_BASELINE.index('Dynamic section')] + '''Dynamic section at offset 0x1800 contains 2 entries:
  Tag        Type                         Name/Value
''' + replacement + '\n 0x0000000000000000 (NULL)               0x0\n'
        verify(one, 'binding-alternative.so')
    return {'status': 'passed', 'positive_cases': 4, 'negative_cases': len(cases), 'metadata_only': True}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--self-test', action='store_true', required=True)
    parser.parse_args()
    print(json.dumps(self_test(), sort_keys=True))

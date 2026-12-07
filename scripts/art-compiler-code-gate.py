#!/usr/bin/env python3
"""A6 M2 gate: compiled x86-64 ART code may reach Thread* only through TEB slot 63.

Disassembles the code that the Windows compiler generated (an OAT file written by
dex2oat.exe and the trampolines and JNI stubs written by codegen-probe.exe) and
fails on any GS or FS access other than `movq %gs:0x1678, <64-bit register>`.
It also reads the OAT header directly from the ELF file and requires the
thread-register key that the Windows runtime checks before it loads an OAT file.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile

SLOT_LOAD = re.compile(r'^movq?%gs:(0x1678|5752),%(r(?:[a-d]x|[sd]i|bp|8|9|1[0-5]))$')
REGISTERS_64 = {'rax', 'rbx', 'rcx', 'rdx', 'rsi', 'rdi', 'rbp', 'r8', 'r9', 'r10', 'r11', 'r12',
                'r13', 'r14', 'r15'}
THREAD_REGISTER_KEY = 'thread-register'
THREAD_REGISTER_VALUE = 'windows-teb-tls-slot-63'
OAT_HEADER_FIELDS = ('oat_checksum', 'instruction_set', 'instruction_set_features_bitmap',
                     'dex_file_count', 'oat_dex_files_offset', 'bcp_bss_info_offset', 'base_oat_offset',
                     'executable_offset', 'jni_dlsym_lookup_trampoline_offset',
                     'jni_dlsym_lookup_critical_trampoline_offset', 'quick_generic_jni_trampoline_offset',
                     'quick_imt_conflict_trampoline_offset', 'quick_resolution_trampoline_offset',
                     'quick_to_interpreter_bridge_offset', 'nterp_trampoline_offset', 'key_value_store_size')


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def elf_sections(data):
    if data[:4] != b'\x7fELF' or data[4] != 2 or data[5] != 1:
        raise ValueError('Expected a 64-bit little-endian ELF file')
    machine = struct.unpack_from('<H', data, 18)[0]
    shoff, = struct.unpack_from('<Q', data, 40)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 58)
    rows = [struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize) for i in range(shnum)]
    names = rows[shstrndx]

    def name(offset):
        start = names[4] + offset
        return data[start:data.index(b'\0', start)].decode()
    return machine, {name(row[0]): {'type': row[1], 'addr': row[3], 'offset': row[4], 'size': row[5],
                                    'link': row[6], 'entsize': row[9]} for row in rows}


def elf_symbols(data, sections, table='.dynsym'):
    symtab = sections[table]
    strtab = list(sections.values())[symtab['link']]
    symbols = {}
    for offset in range(symtab['offset'], symtab['offset'] + symtab['size'], 24):
        name_offset, info, other, shndx, value, size = struct.unpack_from('<IBBHQQ', data, offset)
        start = strtab['offset'] + name_offset
        name = data[start:data.index(b'\0', start)].decode()
        if name:
            symbols[name] = {'value': value, 'size': size}
    return symbols


def oat_header(data):
    machine, sections = elf_sections(data)
    if machine != 62:
        raise ValueError('OAT file is not x86-64 ELF')
    symbols = elf_symbols(data, sections)
    oatdata = symbols['oatdata']['value']
    rodata = sections['.rodata']
    offset = rodata['offset'] + oatdata - rodata['addr']
    magic, version = data[offset:offset + 4], data[offset + 4:offset + 8]
    if magic != b'oat\n':
        raise ValueError('Invalid OAT magic')
    values = struct.unpack_from('<' + 'I' * len(OAT_HEADER_FIELDS), data, offset + 8)
    header = dict(zip(OAT_HEADER_FIELDS, values))
    store_offset = offset + 8 + 4 * len(OAT_HEADER_FIELDS)
    store = data[store_offset:store_offset + header['key_value_store_size']]
    parts = store.split(b'\0')
    keys = {}
    for index in range(0, len(parts) - 1, 2):
        if parts[index]:
            keys[parts[index].decode()] = parts[index + 1].decode(errors='replace').rstrip()
    header['version'] = version.rstrip(b'\0').decode()
    header['key_value_store'] = keys
    header['symbols'] = {name: symbols[name] for name in sorted(symbols) if name.startswith('oat')}
    return header, sections


def wrap_blobs(blobs):
    """One relocatable x86-64 ELF file whose .text holds every blob as a function symbol."""
    text = bytearray()
    entries = []
    for name, code in blobs:
        while len(text) % 16:
            text.append(0xCC)
        entries.append((name, len(text), len(code)))
        text += code
    strtab = bytearray(b'\0')
    symtab = bytearray(24)
    for name, value, size in entries:
        name_offset = len(strtab)
        strtab += name.encode() + b'\0'
        symtab += struct.pack('<IBBHQQ', name_offset, 0x02, 0, 1, value, size)  # local function in .text
    shstrtab = b'\0.text\0.symtab\0.strtab\0.shstrtab\0'
    body = bytearray(64)
    layout = []
    for blob in (bytes(text), bytes(symtab), bytes(strtab), shstrtab):
        while len(body) % 16:
            body.append(0)
        layout.append((len(body), len(blob)))
        body += blob
    while len(body) % 8:
        body.append(0)
    shoff = len(body)
    sections = [bytes(64),
                struct.pack('<IIQQQQIIQQ', 1, 1, 6, 0, *layout[0], 0, 0, 16, 0),
                struct.pack('<IIQQQQIIQQ', 7, 2, 0, 0, *layout[1], 3, len(entries) + 1, 8, 24),
                struct.pack('<IIQQQQIIQQ', 15, 3, 0, 0, *layout[2], 0, 0, 1, 0),
                struct.pack('<IIQQQQIIQQ', 23, 3, 0, 0, *layout[3], 0, 0, 1, 0)]
    for section in sections:
        body += section
    header = b'\x7fELF' + bytes([2, 1, 1, 0]) + bytes(8)
    header += struct.pack('<HHIQQQIHHHHHH', 1, 62, 1, 0, 0, shoff, 0, 64, 0, 0, 64, len(sections), 4)
    body[:64] = header
    return bytes(body)


def disassemble(objdump, path, section=None):
    command = [objdump, '-d', '--no-show-raw-insn']
    if section:
        command.append('--section=' + section)
    command.append(str(path))
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout


def check_listing(listing):
    """Every GS/FS operand must be the TEB slot load; returns instruction statistics."""
    stats = {'instructions': 0, 'slot_loads': 0, 'registers': {}, 'next_use': {}, 'violations': []}
    pending = None
    for line in listing.splitlines():
        match = re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*?)\s*(?:#.*)?$', line)
        if not match:
            continue
        address, mnemonic, operands = match.groups()
        if mnemonic.startswith('(bad)') or mnemonic in ('...',):
            continue
        stats['instructions'] += 1
        compact = (mnemonic + operands).replace(' ', '')
        if pending is not None and f'%{pending}' in operands:
            kind = 'base' if re.search(rf'\(%{pending}[,)]', operands) else 'value'
            key = f'{mnemonic}:{kind}'
            stats['next_use'][key] = stats['next_use'].get(key, 0) + 1
            pending = None
        if '%gs:' in operands or '%fs:' in operands or mnemonic in ('gs', 'fs'):
            slot = SLOT_LOAD.match(compact)
            if slot and slot.group(2) in REGISTERS_64:
                stats['slot_loads'] += 1
                stats['registers'][slot.group(2)] = stats['registers'].get(slot.group(2), 0) + 1
                pending = slot.group(2)
            else:
                stats['violations'].append(f'{address}: {mnemonic} {operands}')
    return stats


def find_objdump(explicit):
    if explicit:
        return explicit
    for candidate in ('llvm-objdump', 'llvm-objdump-18', 'objdump',
                      r'C:\Program Files\LLVM\bin\llvm-objdump.exe'):
        try:
            subprocess.run([candidate, '--version'], capture_output=True, check=True)
            return candidate
        except (OSError, subprocess.CalledProcessError):
            continue
    raise RuntimeError('An x86-64 disassembler (llvm-objdump or GNU objdump) is required')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--objdump')
    parser.add_argument('--probe', required=True, help='codegen-probe.exe output directory')
    parser.add_argument('--oat', required=True, action='append', help='OAT/ODEX file written by dex2oat.exe')
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    objdump = find_objdump(args.objdump)
    version = subprocess.run([objdump, '--version'], capture_output=True, text=True, check=True).stdout
    report = {'passed': False, 'objdump': objdump, 'objdump_version': version.strip().splitlines()[:2],
              'rule': 'only movq %gs:0x1678, <reg64> (TEB TLS slot 63); no other GS or FS access',
              'compiled_code_executed': False}
    out = Path(args.output).resolve()
    try:
        # Self-check: the disassembler must flag a Linux-style Thread access.
        linux_style = bytes.fromhex('65488b042500010000')  # movq %gs:0x100, %rax
        windows_style = bytes.fromhex('654c8b1c2578160000')  # movq %gs:0x1678, %r11
        with tempfile.TemporaryDirectory() as scratch:
            control = Path(scratch) / 'control.o'
            control.write_bytes(wrap_blobs([('linux', linux_style), ('windows', windows_style)]))
            stats = check_listing(disassemble(objdump, control))
        if stats['slot_loads'] != 1 or len(stats['violations']) != 1:
            raise RuntimeError('Disassembler self-check failed: ' + json.dumps(stats))
        report['self_check'] = {'linux_style_rejected': True, 'teb_slot_admitted': True}

        probe = Path(args.probe).resolve()
        manifest = json.loads((probe / 'manifest.json').read_text())
        blobs = []
        for row in manifest['blobs']:
            code = (probe / (row['name'] + '.bin')).read_bytes()
            if len(code) != row['bytes'] or code.hex() != row['hex']:
                raise ValueError('Changed probe blob: ' + row['name'])
            blobs.append((row['name'], code))
        wrapped = out.parent / (out.stem + '-probe.o')
        wrapped.write_bytes(wrap_blobs(blobs))
        listing = disassemble(objdump, wrapped)
        (out.parent / (out.stem + '-probe.txt')).write_text(listing)
        stats = check_listing(listing)
        trampolines = [name for name, _ in blobs if name.startswith('trampoline-')]
        for name, code in blobs:
            if name.startswith('trampoline-'):
                # movq %gs:0x1678, %r11 ; jmp *disp32(%r11) ; int3
                if code[:9] != windows_style or code[9:12] != bytes.fromhex('41ffa3') or code[16:] != b'\xcc':
                    raise ValueError('Unexpected trampoline form: ' + name + ' ' + code.hex())
        report['probe'] = {'blobs': len(blobs), 'trampolines': len(trampolines),
                           'jni_stubs': len(blobs) - len(trampolines), 'sha256': sha256(wrapped.read_bytes()),
                           **stats}
        if stats['violations'] or stats['slot_loads'] < len(blobs):
            raise ValueError('Probe code violates the TEB slot rule')

        report['oat'] = []
        for name in args.oat:
            path = Path(name).resolve()
            data = path.read_bytes()
            header, sections = oat_header(data)
            if header['instruction_set'] != 6:
                raise ValueError('OAT file is not x86-64: ' + path.name)
            if header['key_value_store'].get(THREAD_REGISTER_KEY) != THREAD_REGISTER_VALUE:
                raise ValueError('OAT file lacks the Windows thread-register key: ' + path.name)
            listing = disassemble(objdump, path, '.text') if '.text' in sections else ''
            (out.parent / (out.stem + '-' + path.name + '.txt')).write_text(listing)
            stats = check_listing(listing)
            row = {'file': path.name, 'bytes': len(data), 'sha256': sha256(data), 'header': header,
                   'text_bytes': sections.get('.text', {}).get('size', 0), **stats}
            report['oat'].append(row)
            if stats['violations']:
                raise ValueError('OAT code violates the TEB slot rule: ' + path.name)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        raise
    finally:
        out.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({'passed': report['passed'],
                      'probe_slot_loads': report['probe']['slot_loads'],
                      'oat': [{key: row[key] for key in ('file', 'slot_loads', 'instructions')}
                              for row in report['oat']]}, indent=2))


if __name__ == '__main__':
    main()

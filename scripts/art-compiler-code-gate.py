#!/usr/bin/env python3
"""A6 M2 gate: compiled x86-64 ART code may reach Thread* only through TEB slot 63.

Disassembles the code that the Windows compiler generated (an OAT file written by
dex2oat.exe and the trampolines and JNI stubs written by codegen-probe.exe) and
fails on any GS or FS access other than `movq %gs:0x1678, <64-bit register>`.
It also reads the OAT header directly from the ELF file and requires the
thread-register key that the Windows runtime checks before it loads an OAT file.
A6 M-c: the same rule for the code ART's JIT generated at run time inside an app
process (a dump of its code cache, ANDRODOS_JIT_CODE_DUMP=1, see check_jit_dump).
"""
import argparse
import bisect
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
NON_DETERMINISTIC_FIELDS = {'dex2oat-cmdline': 2048, 'apex-versions': 1024}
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
    keys = {}
    position = 0
    while position < len(store):  # OatHeader::GetNextStoreKeyValuePair
        key_end = store.index(b'\0', position)
        value_end = store.index(b'\0', key_end + 1)
        key = store[position:key_end].decode()
        keys[key] = store[key_end + 1:value_end].decode(errors='replace')
        # Non-deterministic fields are padded with zeros to a fixed length (oat.h).
        padded = NON_DETERMINISTIC_FIELDS.get(key)
        position = (key_end + 1 + padded + 1) if padded else value_end + 1
    header['version'] = version.rstrip(b'\0').decode()
    header['key_value_store'] = keys
    header['symbols'] = {name: symbols[name] for name in sorted(symbols) if name.startswith('oat')}
    return header, sections


def code_info_header(data, offset):
    """ART CodeInfo header: 7 interleaved varints (4-bit sizes, then extra bytes), LSB first."""
    bit = 0

    def read(count):
        nonlocal bit
        value = 0
        for index in range(count):
            byte = data[offset + (bit + index) // 8]
            value |= ((byte >> ((bit + index) % 8)) & 1) << index
        bit += count
        return value
    values = [read(4) for _ in range(7)]
    values = [read((value - 11) * 8) if value > 11 else value for value in values]
    return dict(zip(('flags', 'code_size', 'packed_frame_size', 'core_spill_mask', 'fp_spill_mask',
                     'number_of_dex_registers', 'bit_table_flags'), values))


TRAMPOLINE_BYTES = 17
TRAMPOLINE_FIELDS = ('jni_dlsym_lookup_trampoline_offset', 'jni_dlsym_lookup_critical_trampoline_offset',
                     'quick_generic_jni_trampoline_offset', 'quick_imt_conflict_trampoline_offset',
                     'quick_resolution_trampoline_offset', 'quick_to_interpreter_bridge_offset',
                     'nterp_trampoline_offset')


def oat_trampolines(header):
    """(name, address) of each trampoline the oat file carries (a boot image's first oat file)."""
    oatdata = header['symbols']['oatdata']['value']
    return [(field.removesuffix('_offset'), oatdata + header[field]) for field in TRAMPOLINE_FIELDS if header[field]]


def oat_methods(data, sections, header):
    """Compiled method bodies in .text: OatQuickMethodHeader (code_info_offset) before 16-byte
    aligned code; CodeInfo (in .rodata) holds the code size. Padding between bodies is zero."""
    symbols = header['symbols']
    text = sections['.text']
    start = text['addr'] + 0
    end = symbols['oatlastword']['value'] + 4
    rodata_start = symbols['oatdata']['value']
    rodata_end = symbols['oatexec']['value']

    def file_offset(address):
        for section in sections.values():
            if section['type'] == 1 and section['addr'] <= address < section['addr'] + section['size']:
                return section['offset'] + address - section['addr']
        raise ValueError('Address outside the OAT file: ' + hex(address))
    methods = []
    position = start
    # The first oat file of a boot image starts .text with the runtime trampolines (each
    # `movq %gs:0x1678, %r11; jmp *disp32(%r11); int3`); compiled bodies follow them.
    for _, address in oat_trampolines(header):
        position = max(position, address + TRAMPOLINE_BYTES)
    while True:
        code = (position + 4 + 15) & ~15
        if code >= end:
            break
        code_info_offset, = struct.unpack_from('<I', data, file_offset(code - 4))
        if code_info_offset == 0:
            position = code
            continue
        code_info = code - code_info_offset
        if not rodata_start <= code_info < rodata_end:
            raise ValueError(f'Method header at {code - 4:#x} does not point into the OAT data')
        size = code_info_header(data, file_offset(code_info))['code_size']
        if size == 0 or code + size > end:
            raise ValueError(f'Invalid compiled code size {size} at {code:#x}')
        methods.append((code, size, data[file_offset(code):file_offset(code) + size]))
        position = code + size
    return methods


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
    return bytes(body), [(value, size) for _, value, size in entries]


def disassemble(objdump, path, section=None):
    command = [objdump, '-d', '--no-show-raw-insn']
    if section:
        command.append('--section=' + section)
    command.append(str(path))
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout


def check_listing(listing, functions):
    """Every GS/FS operand in code must be the TEB slot load; returns instruction statistics.

    `functions` are the (start, size) of each code body in the listing. The x86-64 backend
    appends a constant area (literals, switch tables) to a method's code; code refers to it
    RIP-relative, so the lowest RIP-relative target inside a body is where its data begins.
    Bytes from there on are data and are not decoded as instructions.
    """
    stats = {'instructions': 0, 'slot_loads': 0, 'registers': {}, 'next_use': {}, 'violations': [],
             'constant_area_bytes': 0, 'bodies_with_constant_area': 0, 'thread_calls': {}}
    rows = []
    for line in listing.splitlines():
        match = re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*?)\s*$', line)
        if not match:
            continue
        address, mnemonic, rest = match.groups()
        operands, _, comment = rest.partition('#')
        rows.append((int(address, 16), mnemonic, operands.strip(), comment.strip()))
    starts = sorted(start for start, _ in functions)
    ends = dict(functions)
    limits = {start: start + ends[start] for start in starts}

    def owner(address):
        index = bisect.bisect_right(starts, address) - 1
        if index >= 0 and address < starts[index] + ends[starts[index]]:
            return starts[index]
        return None
    for address, mnemonic, operands, comment in rows:
        start = owner(address)
        # llvm-objdump prints `# 0x4018 <...>`, GNU objdump `# 4018 <...>`.
        target = re.match(r'(?:0x)?([0-9a-f]+)\b', comment) if '(%rip)' in operands else None
        if start is not None and target:
            value = int(target.group(1), 16)
            if start <= value < start + ends[start]:
                limits[start] = min(limits[start], value)
    for start in starts:
        if limits[start] < start + ends[start]:
            stats['bodies_with_constant_area'] += 1
            stats['constant_area_bytes'] += start + ends[start] - limits[start]
    pending = None
    for address, mnemonic, operands, comment in rows:
        start = owner(address)
        if start is None or address >= limits[start]:
            continue  # alignment padding between bodies, or a constant area
        if mnemonic.startswith('(bad)') or mnemonic == '<unknown>':
            stats['violations'].append(f'{address:x}: undecodable instruction in code')
            continue
        stats['instructions'] += 1
        compact = (mnemonic + operands).replace(' ', '')
        if pending is not None and f'%{pending}' in operands:
            kind = 'base' if re.search(rf'\(%{pending}[,)]', operands) else 'value'
            key = f'{mnemonic}:{kind}'
            stats['next_use'][key] = stats['next_use'].get(key, 0) + 1
            # call/jmp *offset(thread): an entrypoint read from Thread.
            called = re.fullmatch(rf'\*(0x[0-9a-f]+)\(%{pending}\)', operands.replace(' ', ''))
            if mnemonic.startswith(('call', 'jmp')) and called:
                offset = str(int(called.group(1), 16))
                stats['thread_calls'][offset] = stats['thread_calls'].get(offset, 0) + 1
            pending = None
        if '%gs:' in operands or '%fs:' in operands or mnemonic in ('gs', 'fs'):
            slot = SLOT_LOAD.match(compact)
            if slot and slot.group(2) in REGISTERS_64:
                stats['slot_loads'] += 1
                stats['registers'][slot.group(2)] = stats['registers'].get(slot.group(2), 0) + 1
                pending = slot.group(2)
            else:
                stats['violations'].append(f'{address:x}: {mnemonic} {operands}')
    return stats


JIT_MAGIC = b'ADRJIT01'


def jit_bodies(data):
    """(name, address, code) of each JIT code body in a dump written by AndroDosJitCodeDump."""
    if data[:8] != JIT_MAGIC:
        raise ValueError('Not a JIT code dump')
    position, bodies = 8, []
    while position < len(data):
        length, = struct.unpack_from('<I', data, position)
        position += 4
        name = data[position:position + length].decode('utf-8', 'replace')
        position += length
        address, size = struct.unpack_from('<QI', data, position)
        position += 12
        code = data[position:position + size]
        if len(code) != size or size == 0:
            raise ValueError('Truncated JIT code dump')
        position += size
        bodies.append((name, address, code))
    return bodies


def self_check(objdump):
    """The disassembler must flag a Linux-style Thread access and admit the TEB slot load."""
    linux_style = bytes.fromhex('65488b042500010000')  # movq %gs:0x100, %rax
    windows_style = bytes.fromhex('654c8b1c2578160000')  # movq %gs:0x1678, %r11
    with tempfile.TemporaryDirectory() as scratch:
        control = Path(scratch) / 'control.o'
        image, functions = wrap_blobs([('linux', linux_style), ('windows', windows_style)])
        control.write_bytes(image)
        stats = check_listing(disassemble(objdump, control), functions)
    if stats['slot_loads'] != 1 or len(stats['violations']) != 1:
        raise RuntimeError('Disassembler self-check failed: ' + json.dumps(stats))
    return {'linux_style_rejected': True, 'teb_slot_admitted': True}


def check_jit_dump(objdump, path, listing_path=None):
    """A6 M-c: every body of an app's JIT code cache (methods, OSR code, JNI stubs) reaches
    Thread* only through the TEB slot. Returns statistics; `violations` must be empty."""
    data = Path(path).read_bytes()
    bodies = jit_bodies(data)
    image, functions = wrap_blobs([(f'jit_{index}', code) for index, (_, _, code) in enumerate(bodies)])
    with tempfile.TemporaryDirectory() as scratch:
        wrapped = Path(scratch) / 'jit.o'
        wrapped.write_bytes(image)
        listing = disassemble(objdump, wrapped) if bodies else ''
    if listing_path:
        Path(listing_path).write_text(listing)
    stats = check_listing(listing, functions)
    return {'file': Path(path).name, 'sha256': sha256(data), 'bodies': len(bodies),
            'jni_stubs': sum(name.startswith('jni:') for name, _, _ in bodies),
            'code_bytes': sum(len(code) for _, _, code in bodies),
            'self_check': self_check(objdump), **stats}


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
    parser.add_argument('--jit-dump', action='append', default=[],
                        help='A6 M-c: JIT code dump of an app process (ANDRODOS_JIT_CODE_DUMP=1)')
    parser.add_argument('--boot-image-component', action='append', default=[],
                        help='Another oat file of a multi-image boot image whose first --oat carries the key '
                             '(upstream writes the key-value store into the first oat file only)')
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
        windows_style = bytes.fromhex('654c8b1c2578160000')  # movq %gs:0x1678, %r11
        report['self_check'] = self_check(objdump)

        probe = Path(args.probe).resolve()
        manifest = json.loads((probe / 'manifest.json').read_text())
        blobs = []
        for row in manifest['blobs']:
            code = (probe / (row['name'] + '.bin')).read_bytes()
            if len(code) != row['bytes'] or code.hex() != row['hex']:
                raise ValueError('Changed probe blob: ' + row['name'])
            blobs.append((row['name'], code))
        wrapped = out.parent / (out.stem + '-probe.o')
        image, functions = wrap_blobs(blobs)
        wrapped.write_bytes(image)
        listing = disassemble(objdump, wrapped)
        (out.parent / (out.stem + '-probe.txt')).write_text(listing)
        stats = check_listing(listing, functions)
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
        if args.boot_image_component and len(args.oat) != 1:
            raise ValueError('Boot image components belong to exactly one first oat file')
        for name in args.oat + args.boot_image_component:
            path = Path(name).resolve()
            data = path.read_bytes()
            header, sections = oat_header(data)
            if header['instruction_set'] != 6:
                raise ValueError('OAT file is not x86-64: ' + path.name)
            if name in args.boot_image_component:
                # The runtime admits such a file only as a later component of a boot image.
                if header['key_value_store_size'] != 0:
                    raise ValueError('Boot image component has its own key-value store: ' + path.name)
            elif header['key_value_store'].get(THREAD_REGISTER_KEY) != THREAD_REGISTER_VALUE:
                raise ValueError('OAT file lacks the Windows thread-register key: ' + path.name)
            # Disassemble each compiled body on its own (the OAT .text symbol is a data object,
            # and method headers and padding between bodies are not code).
            # A boot image component with nothing compiled has an empty .text.
            has_code = sections.get('.text', {}).get('size', 0) > 0
            methods = oat_methods(data, sections, header) if has_code else []
            trampolines = []
            for trampoline, address in (oat_trampolines(header) if has_code else []):
                text = sections['.text']
                code = data[text['offset'] + address - text['addr']:][:TRAMPOLINE_BYTES]
                if code[:9] != windows_style or code[9:12] != bytes.fromhex('41ffa3') or code[16:] != b'\xcc':
                    raise ValueError('Unexpected oat trampoline form: ' + trampoline + ' ' + code.hex())
                trampolines.append((trampoline, code))
            wrapped = out.parent / (out.stem + '-' + path.name + '.o')
            image, functions = wrap_blobs(trampolines + [(f'method_{code:x}', body) for code, _, body in methods])
            wrapped.write_bytes(image)
            listing = disassemble(objdump, wrapped) if methods or trampolines else ''
            (out.parent / (out.stem + '-' + path.name + '.txt')).write_text(listing)
            stats = check_listing(listing, functions)
            row = {'file': path.name, 'bytes': len(data), 'sha256': sha256(data), 'header': header,
                   'text_bytes': sections.get('.text', {}).get('size', 0), 'trampolines': len(trampolines),
                   'code_bodies': len(methods),
                   'code_bytes': sum(size for _, size, _ in methods), **stats}
            report['oat'].append(row)
            if stats['violations']:
                raise ValueError('OAT code violates the TEB slot rule: ' + path.name)
        report['jit'] = []
        for name in args.jit_dump:
            row = check_jit_dump(objdump, name, out.parent / (out.stem + '-' + Path(name).name + '.txt'))
            report['jit'].append(row)
            if row['violations'] or not row['bodies'] or row['slot_loads'] < 1:
                raise ValueError('JIT code violates the TEB slot rule or is empty: ' + name)
        entrypoints = probe / 'entrypoints.json'
        if entrypoints.is_file():
            names = {str(row['offset']): row['name'] for row in json.loads(entrypoints.read_text())['quick']}
            for row in [report['probe']] + report['oat'] + report['jit']:
                row['entrypoints_called'] = {names.get(offset, 'unknown@' + offset): count
                                             for offset, count in sorted(row['thread_calls'].items())}
                if any(name.startswith('unknown@') for name in row['entrypoints_called']):
                    raise ValueError('Compiled code calls an unknown Thread entrypoint')
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        raise
    finally:
        out.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({'passed': report['passed'],
                      'probe_slot_loads': report['probe']['slot_loads'],
                      'oat': [{key: row[key] for key in ('file', 'code_bodies', 'slot_loads', 'instructions')}
                              for row in report['oat']]}, indent=2))


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Count GS-relative (Thread*) instructions in ART x86-64 compiled code.

Input: a perf jitdump file (jit-PID.dump) written by the original ART JIT
when the runtime runs with `-Xcompiler-option --generate-debug-info`
(compiler/jit/jit_logger.cc). Each JIT_CODE_LOAD record carries the method
name and its machine code. The code is disassembled with GNU objdump and
every instruction with a GS segment override is classified.

Usage: jitdump_gs_count.py <jit-PID.dump> [--objdump objdump] [--json out.json]
"""
import argparse
import collections
import json
import re
import struct
import subprocess
import tempfile
from pathlib import Path


def records(data):
    magic, version, header_size = struct.unpack_from('<III', data, 0)
    if magic != 0x4A695444:
        raise ValueError('not a jitdump file')
    offset = header_size
    while offset + 16 <= len(data):
        event, size, _ = struct.unpack_from('<IIQ', data, offset)
        if size < 16 or offset + size > len(data):
            break
        if event == 0:  # kLoad
            _, _, _, address, code_size, _ = struct.unpack_from('<IIQQQQ', data, offset + 16)
            body = offset + 16 + 40
            end_name = data.index(b'\0', body)
            name = data[body:end_name].decode('utf-8', 'replace')
            code = data[end_name + 1:end_name + 1 + code_size]
            yield name, address, code
        offset += size


def disassemble(code, objdump):
    with tempfile.NamedTemporaryFile(suffix='.bin') as f:
        f.write(code)
        f.flush()
        out = subprocess.run([objdump, '-D', '-b', 'binary', '-m', 'i386:x86-64', f.name],
                             capture_output=True, text=True, check=True).stdout
    lines = []
    for line in out.splitlines():
        m = re.match(r'\s*[0-9a-f]+:\s+((?:[0-9a-f]{2} )+)\s*(.*)', line)
        if m and m.group(2):
            lines.append((m.group(2).strip(), len(m.group(1).split())))
    return lines


def rewritten_length(text, length):
    """Length of the same access through a base register instead of
    %gs:disp32 (no GS prefix, no SIB byte; REX added if absent; disp8 when
    the Thread offset is below 128)."""
    m = re.search(r'%gs:(0x[0-9a-f]+)', text)
    offset = int(m.group(1), 16) if m else 0x1000
    new = length - 2 + 1  # drop 0x65 and SIB; assume one REX byte is added
    if offset < 128:
        new -= 3
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dump')
    parser.add_argument('--objdump', default='objdump')
    parser.add_argument('--json')
    args = parser.parse_args()
    data = Path(args.dump).read_bytes()
    methods = 0
    code_bytes = 0
    instructions = 0
    gs_total = 0
    by_kind = collections.Counter()
    by_offset = collections.Counter()
    per_method = []
    delta_slot = 0
    delta_reg = 0
    for name, _, code in records(data):
        lines = disassemble(code, args.objdump)
        gs = [l for l, _ in lines if '%gs:' in l]
        for l, n in lines:
            if '%gs:' in l:
                base = rewritten_length(l, n)
                delta_slot += base + 9 - n   # movq %gs:slot,%r11 (9 bytes) + base form
                delta_reg += base - n        # base form on a reserved register
        methods += 1
        code_bytes += len(code)
        instructions += len(lines)
        gs_total += len(gs)
        per_method.append(len(gs))
        for l in gs:
            mnemonic = l.split()[0]
            by_kind[mnemonic] += 1
            m = re.search(r'%gs:(0x[0-9a-f]+)', l)
            if m:
                by_offset[m.group(1)] += 1
    result = {
        'source': 'ART JIT x86-64 code (jitdump)',
        'methods': methods,
        'code_bytes': code_bytes,
        'instructions': instructions,
        'gs_instructions': gs_total,
        'gs_per_method_avg': round(gs_total / methods, 2) if methods else 0,
        'gs_per_kib_code': round(gs_total * 1024 / code_bytes, 2) if code_bytes else 0,
        'gs_share_of_instructions_percent': round(100 * gs_total / instructions, 2) if instructions else 0,
        'code_size_delta_teb_slot_percent': round(100 * delta_slot / code_bytes, 2) if code_bytes else 0,
        'code_size_delta_reserved_register_percent': round(100 * delta_reg / code_bytes, 2) if code_bytes else 0,
        'methods_without_gs': sum(1 for n in per_method if n == 0),
        'gs_by_mnemonic': dict(by_kind.most_common()),
        'gs_by_thread_offset_top': dict(by_offset.most_common(12)),
    }
    text = json.dumps(result, indent=2)
    print(text)
    if args.json:
        Path(args.json).write_text(text + '\n')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Replace expanded ART x64 GS field accesses with native Windows PE TLS.

Input must be COFF-compatible assembly already expanded by LLVM MC. All
unrecognized GS instructions or CFA expressions fail closed. FS/GS bases and
non-destination registers are preserved. Source RSP means the original RSP.
"""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import re


def transform(text):
    output=[]
    counts=collections.Counter()
    cfa='rsp'
    states=[]
    in_function=False
    for number,line in enumerate(text.splitlines(),1):
        code_line=line.split('#',1)[0]
        stripped=code_line.strip()
        if stripped.startswith('.cfi_startproc'):
            cfa='rsp';states=[];in_function=True
        elif stripped.startswith('.cfi_endproc'):
            in_function=False
        elif stripped.startswith('.cfi_def_cfa '):
            cfa=stripped.split(None,1)[1].split(',')[0].strip().lstrip('%')
        elif stripped.startswith('.cfi_def_cfa_register'):
            cfa=stripped.split(None,1)[1].strip().lstrip('%')
        elif stripped=='.cfi_remember_state':
            states.append(cfa)
        elif stripped=='.cfi_restore_state':
            if not states:raise ValueError(f'CFI state underflow at line {number}')
            cfa=states.pop()
        elif stripped.startswith('.cfi_escape'):
            values=[int(v.strip(),0) for v in stripped.split(None,1)[1].split(',')]
            if values and values[0]==15:cfa='expression'
        if '%gs:' not in code_line:
            output.append(line);continue
        if not in_function or cfa not in ('rsp','rbp'):
            raise ValueError(f'Unsupported CFA for TLS access at line {number}: {cfa}')
        match=re.fullmatch(r'\s*(movq|movl|cmpq|cmpl|pushq)\s+(.*?)\s*',code_line)
        if not match:raise ValueError(f'Unsupported GS instruction at line {number}: {line}')
        operation,arguments=match.groups()
        operands=[v.strip() for v in arguments.split(',')]
        memory=[i for i,v in enumerate(operands) if re.fullmatch(r'%gs:\d+',v)]
        if len(memory)!=1 or len(operands)!=(1 if operation=='pushq' else 2):
            raise ValueError(f'Unsupported GS operands at line {number}: {line}')
        at=memory[0];offset=operands[at].split(':')[1]
        code=['.cfi_remember_state','pushq %r10']
        if cfa=='rsp':code.append('.cfi_adjust_cfa_offset 8')
        code.append('pushq %r11')
        if cfa=='rsp':code.append('.cfi_adjust_cfa_offset 8')
        code += ['movl _tls_index(%rip), %r10d','movq %gs:0x58, %r11',
                 'movq (%r11,%r10,8), %r11',
                 'movq androdos_art_current_thread@SECREL32(%r11), %r11']
        target=f'{offset}(%r11)'
        if operation=='pushq':
            code += [f'movq {target}, %r10','xchgq %r10, 8(%rsp)','popq %r11']
        elif operation.startswith('cmp'):
            if at!=1 or not re.fullmatch(r'\$-?\d+',operands[0]):
                raise ValueError(f'Unsupported TLS comparison at line {number}')
            code += [f'{operation} {operands[0]}, {target}','popq %r11','popq %r10']
        elif at==0:
            destination=operands[1]
            register_pattern=r'%r(?:ax|bx|cx|dx|si|di|bp|[89]|1[0-5])' if operation=='movq' else r'%(?:e(?:ax|bx|cx|dx|si|di|bp)|r(?:[89]|1[0-5])d)'
            if not re.fullmatch(register_pattern,destination):
                raise ValueError(f'Unsupported TLS load destination at line {number}: {destination}')
            code.append(f'{operation} {target}, {destination}')
            if destination in ('%r11','%r11d'):code += ['leaq 8(%rsp), %rsp','popq %r10']
            elif destination in ('%r10','%r10d'):code += ['popq %r11','leaq 8(%rsp), %rsp']
            else:code += ['popq %r11','popq %r10']
        else:
            source=operands[0]
            if source=='%rsp' and operation=='movq':
                code += ['leaq 16(%rsp), %r10',f'movq %r10, {target}']
            elif source in ('%r10','%r10d','%r11','%r11d'):
                saved=8 if source.startswith('%r10') else 0
                temporary='%r10' if operation=='movq' else '%r10d'
                code += [f'{operation} {saved}(%rsp), {temporary}',f'{operation} {temporary}, {target}']
            elif re.fullmatch(r'%(?:r(?:ax|bx|cx|dx|si|di|bp|[89]|1[2-5])|e(?:ax|bx|cx|dx|si|di|bp)|r(?:[89]|1[2-5])d)|\$-?\d+',source):
                code.append(f'{operation} {source}, {target}')
            else:raise ValueError(f'Unsupported TLS store at line {number}: {source}')
            code += ['popq %r11','popq %r10']
        code.append('.cfi_restore_state')
        output += [f'\t# Native PE TLS expansion of: {stripped}']+['\t'+v for v in code]
        counts[operation]+=1
    return '\n'.join(output)+'\n',dict(counts)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input',required=True);parser.add_argument('--output',required=True)
    parser.add_argument('--report',required=True)
    args=parser.parse_args();source=Path(args.input).read_bytes()
    result,counts=transform(source.decode());data=result.encode();Path(args.output).write_bytes(data)
    Path(args.report).write_text(json.dumps({'input_sha256':hashlib.sha256(source).hexdigest(),
        'output_sha256':hashlib.sha256(data).hexdigest(),'tls_instructions':counts,
        'native_pe_tls':True,'fs_gs_bases_preserved':True,'art_vm_created':False,'java_executed':False},indent=2)+'\n')


if __name__=='__main__':main()

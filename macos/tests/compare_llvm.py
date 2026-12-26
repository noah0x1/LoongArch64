#!/usr/bin/env python3
"""Compares the output of dump.cpp with llvm-mc (LLVM 18 or newer).

Usage: dump | compare_llvm.py [path to llvm-mc]
"""
import re
import subprocess
import sys

# Short forms that LLVM prints and that dump.cpp leaves out on purpose
ALIASES = {('andi', 'nop'), ('or', 'move'), ('jirl', 'jr'), ('jirl', 'ret')}
FEATURES = '+f,+d,+lsx,+lasx,+lvz,+lbt'


def operands(text):
    number = re.compile(r'-?(0x[0-9a-f]+|\d+)')
    return [str(int(o, 0)) if number.fullmatch(o) else o for o in text.split(',') if o]


def llvm(words, tool):
    data = '\n'.join(' '.join('0x' + w[i:i + 2] for i in (6, 4, 2, 0)) for w in words)
    out = subprocess.run([tool, '--disassemble', '--triple=loongarch64', '--mattr=' + FEATURES, '--show-encoding'],
                         input=data, capture_output=True, text=True).stdout
    result = {}
    for line in out.splitlines():
        m = re.match(r'\s*(\S+)\s*(.*?)\s*# encoding: \[(.*?)\]', line)
        if m:
            word = ''.join(b[2:] for b in reversed(m[3].split(',')))
            result[word] = m[1], operands(m[2].replace(' ', ''))
    return result


def main():
    ours = [line.rstrip('\n').split('\t') for line in sys.stdin]
    if not ours:
        sys.exit('no input')
    reference = llvm([o[0] for o in ours], sys.argv[1] if len(sys.argv) > 1 else 'llvm-mc')
    errors = 0
    for word, name, ops in ours:
        ref = reference.get(word)
        if ref and ((name, ref[0]) in ALIASES or (name, operands(ops)) == ref):
            continue
        errors += 1
        print('%s: %s %s, LLVM says %s' % (word, name, ops, '%s %s' % (ref[0], ','.join(ref[1])) if ref else 'invalid'))
    print('%d instructions checked, %d different' % (len(ours), errors))
    sys.exit(errors != 0)


if __name__ == '__main__':
    main()

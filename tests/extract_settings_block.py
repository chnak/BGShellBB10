#!/usr/bin/env python3
"""Extract the pure logic of the settings model out of settingsitems.*.

The BB10 build needs the QNX/qcc toolchain and the Qt4 headers, which a
normal dev box does not have.  To still be able to exercise the model there,
we lift the exact source lines (no retyping, no copies drifting apart) into
an .inc file that tests/settings_model_hostcheck.cpp #includes.

    usage: extract_settings_block.py <settingsitems.cpp> <settingsitems.h> <out-dir>

Writes <out-dir>/settingsitems.inc  - the class, its methods and the item
       list, verbatim, with the QtGui-only half left behind
"""
import io
import os
import re
import sys


def read(path):
    src = io.open(path, encoding='utf-8', errors='replace').read()
    return src.replace('\r\n', '\n')


def slice_between(lines, start_pred, end_pred, what):
    a = None
    for i, line in enumerate(lines):
        if start_pred(line):
            a = i
            break
    if a is None:
        sys.exit('extract_settings_block: not found: %s (start)' % what)
    for j in range(a, len(lines)):
        if end_pred(lines[j]):
            return a, j
    sys.exit('extract_settings_block: not found: %s (end)' % what)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.strip())
    cpp_path, hdr_path, out_dir = sys.argv[1], sys.argv[2], sys.argv[3]

    cpp = read(cpp_path)
    hdr = read(hdr_path)
    cpp_lines = cpp.split('\n')
    hdr_lines = hdr.split('\n')

    # 1. the enum and the class, out of the header
    enum_a, enum_b = slice_between(
        hdr_lines,
        lambda l: l.startswith('enum SettingsKind'),
        lambda l: l.strip() == '};',
        'enum SettingsKind')
    cls_a, cls_b = slice_between(
        hdr_lines,
        lambda l: l.startswith('class SettingsItem'),
        lambda l: l.strip() == '};',
        'class SettingsItem')

    # 2. the anonymous namespace with the key names and the helpers
    ns_a, ns_b = slice_between(
        cpp_lines,
        lambda l: l.startswith('namespace {'),
        lambda l: l.startswith('} // namespace'),
        'anonymous namespace')

    # 3. the model methods and the item list, up to the QtGui half
    m_a, m_b = slice_between(
        cpp_lines,
        lambda l: l.startswith('SettingsItem SettingsItem::choice'),
        lambda l: l.startswith('// The control for one row:'),
        'the model methods')

    out = []
    out.append('// Lifted verbatim from settingsitems.h / settingsitems.cpp by')
    out.append('// tests/extract_settings_block.py - do not edit by hand.')
    out.append('')
    out.extend(hdr_lines[enum_a:enum_b + 1])
    out.append('')
    out.extend(hdr_lines[cls_a:cls_b + 1])
    out.append('')
    out.extend(cpp_lines[ns_a:ns_b + 1])
    out.append('')
    out.extend(cpp_lines[m_a:m_b])

    if not os.path.isdir(out_dir):
        os.makedirs(out_dir)
    path = os.path.join(out_dir, 'settingsitems.inc')
    io.open(path, 'w', encoding='utf-8').write('\n'.join(out).rstrip() + '\n')

    sys.stdout.write('extracted class %d lines, namespace %d, methods %d\n'
                     % (cls_b - cls_a + 1, ns_b - ns_a, m_b - m_a))


if __name__ == '__main__':
    main()

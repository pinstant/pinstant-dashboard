#!/usr/bin/env python3
"""sync_pgl_host.py - refresh the host preview's copy of pgl from an SDK.

test/support/pgl holds a snapshot of pgl's front-end so the UI preview
(test/ui_host) builds on a PC with no SDK libraries. This copies the files
the snapshot takes unchanged from the SDK, keeping this project's licence
note on the two files that have one. pgl_soft.c (the software rasteriser) is
this project's own and is not touched.

    python tools/sync_pgl_host.py [--check] [path/to/sdk]

--check: change nothing; exit 1 if the snapshot differs from the SDK.
SPDX-License-Identifier: MIT
"""
import os, sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
DST = os.path.join(ROOT, 'test', 'support', 'pgl')
# SDK path -> snapshot path
FILES = [('runtime/pgl/pgl.c', 'pgl.c'), ('runtime/pgl/pgl_backend.h', 'pgl_backend.h'),
         ('runtime/pgl/pgl_fx.c', 'pgl_fx.c'), ('include/pgl/pgl_fx.h', 'include/pgl/pgl_fx.h'),
         ('include/pgl/pgl_fx_ref.h', 'include/pgl/pgl_fx_ref.h')]
# The snapshot's own header lines (SDK text -> snapshot text).
HEAD = {
    'pgl.c': ('// SPDX-License-Identifier: MIT\n// Copyright (c) 2026 The Pinstant SDK authors (relicensed from the\n'
              '// Pi400ConsoleProject by its authors).\n', '// GPL-2.0-or-later (this project).\n'),
    'pgl_backend.h': ('// SPDX-License-Identifier: MIT\n// pgl_backend.h', '// pgl_backend.h'),
}
HEAD2 = {
    'pgl_backend.h': ('// rasteriser back-end: pgl_v3d.c (the V3D 4.2 GPU, through pin_abi.h).\n'
                      '// Copyright (c) 2026 The Pinstant SDK authors (relicensed MIT from the\n'
                      '// Pi400ConsoleProject, same authors).\n',
                      '// rasteriser back-end: pgl_v3d.c (the V3D 4.2 GPU, on the Pi) or\n'
                      '// test/quake_host/pgl_soft.c (a reference software rasteriser for host\n'
                      '// tests). GPL-2.0-or-later.\n'),
}


def want(sdk, src, dst):
    s = open(os.path.join(sdk, src), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    for table in (HEAD, HEAD2):
        if dst in table:
            a, b = table[dst]
            if a not in s:
                sys.exit('sync_pgl_host: %s: expected header text not found' % src)
            s = s.replace(a, b, 1)
    return s


def main():
    args = [a for a in sys.argv[1:] if a != '--check']
    sdk = args[0] if args else os.path.join(ROOT, '..', 'sdk')
    if not os.path.exists(os.path.join(sdk, 'include/pgl/pgl_fx.h')):
        print('sync_pgl_host: %s has no pgl effects; nothing to compare' % os.path.normpath(sdk))
        return 0
    bad = 0
    for src, dst in FILES:
        s = want(sdk, src, dst)
        p = os.path.join(DST, dst)
        have = open(p, encoding='utf-8', newline='').read().replace('\r\n', '\n') if os.path.exists(p) else None
        if have == s:
            continue
        if '--check' in sys.argv:
            print('sync_pgl_host: %s differs from the SDK\'s %s' % (dst, src))
            bad = 1
        else:
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, 'w', encoding='utf-8', newline='\n').write(s)
            print('updated', dst)
    return bad


if __name__ == '__main__':
    sys.exit(main())

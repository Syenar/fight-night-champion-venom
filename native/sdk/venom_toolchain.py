"""Venom Online M0.4: toolchain pinning and verification for deterministic (online) builds.

The online build profile requires the exact toolchain recorded in venom-toolchain-lock.json:
  * LLVM 23.1.4 (runtime, CLI, guest title objects) and LLVM 22.1.8 (GPU plugin, title
    link): clang++/clang/lld-link binaries and the clang resource headers;
  * the MSVC STL/CRT headers and x64 import libraries (MSVC tools version and tree hash);
  * the Windows SDK UCRT/UM/shared headers and x64 import libraries (version and tree hash).
The CRT model stays /MD; determinism comes from the no-UCRT-floating-point audit, but the
headers decide inlined STL code (for example unordered_map growth) and the import
libraries decide what links, so both are pinned.

The MSVC and SDK locations are discovered offline from clang's own driver (-###) unless
given explicitly, verified against the lock, and then forced on every compile and link with
-Xmicrosoft-visualc-tools-root / -Xmicrosoft-windows-sdk-root / -Xmicrosoft-windows-sdk-version.
A mismatch refuses the online build (offline builds keep their current behaviour).

Usage (record a lock from the machine that qualified the release):
  python -I venom_toolchain.py record --clang23 <clang++.exe> --clang22 <clang++.exe> --out lock.json
Usage (verify):
  python -I venom_toolchain.py verify --clang23 ... --clang22 ... [--lock lock.json]
"""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import subprocess
import sys

PACKAGE = Path(__file__).resolve().parent
DEFAULT_LOCK = PACKAGE / 'venom-toolchain-lock.json'
# v0.1.12: the exact MSVC and Windows SDK files the lock stands for (extra files, such as a Windows Driver
# Kit or optional Visual Studio components installed in the same folders, are ignored). The identity
# stays the hash of the lock; these lists decide which installed or downloaded folders match it.
FILES = PACKAGE / 'venom-toolchain-files.json'
LLVM_FILES = ('bin/clang++.exe', 'bin/clang.exe', 'bin/lld-link.exe', 'bin/llvm-lib.exe',
              'bin/llvm-rc.exe', 'bin/llvm-mt.exe', 'bin/llvm-ar.exe')


def file_sha(path):
    h = sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def tree_sha(root, patterns=('*',)):
    """Hash of every file below root (sorted relative POSIX paths and file hashes)."""
    root = Path(root)
    files = sorted({p for pattern in patterns for p in root.rglob(pattern) if p.is_file()})
    h = sha256()
    for p in files:
        rel = p.relative_to(root).as_posix().lower()
        h.update(rel.encode('utf-8') + b'\0' + file_sha(p).encode('ascii') + b'\n')
    return {'files': len(files), 'sha256': h.hexdigest()}


def clang_version(clang):
    line = subprocess.check_output([str(clang), '--version'], text=True).splitlines()[0]
    m = re.search(r'clang version (\d+\.\d+\.\d+)', line)
    if not m:
        raise ValueError(f'Cannot read clang version: {line}')
    return m.group(1), line


def llvm_root(clang):
    return Path(clang).resolve().parent.parent


def discover_msvc_sdk(clang):
    """Ask clang's driver which MSVC and Windows SDK include directories it would use."""
    out = subprocess.run([str(clang), '-###', '-c', '-x', 'c++', 'NUL'], capture_output=True,
                         text=True, cwd=str(Path(clang).parent)).stderr
    incs = re.findall(r'"-internal-isystem"\s+"([^"]+)"', out)
    msvc = sdk = sdk_version = None
    for inc in incs:
        p = Path(inc.replace('\\\\', '\\'))
        parts = [x.lower() for x in p.parts]
        if p.name.lower() == 'include' and 'msvc' in parts and msvc is None:
            msvc = p.parent
        if p.name.lower() == 'ucrt' and 'include' in parts and sdk is None:
            sdk_version = p.parent.name
            sdk = p.parent.parent.parent
    if not (msvc and sdk):
        raise ValueError('clang did not report MSVC and Windows SDK include directories')
    return msvc, sdk, sdk_version


def stl_version(msvc):
    text = (Path(msvc) / 'include/yvals_core.h').read_text(encoding='utf-8', errors='replace')
    ver = re.search(r'#define _MSVC_STL_VERSION\s+(\d+)', text).group(1)
    upd = re.search(r'#define _MSVC_STL_UPDATE\s+(\d+L)', text).group(1)
    return ver, upd


def describe(clang23, clang22, msvc=None, sdk=None, sdk_version=None):
    record = {'schema': 'venom-toolchain-lock/1', 'llvm': {}}
    for key, clang in (('clang23', clang23), ('clang22', clang22)):
        version, line = clang_version(clang)
        root = llvm_root(clang)
        major = version.split('.')[0]
        record['llvm'][key] = {
            'version': version,
            'versionLine': line,
            'files': {rel: file_sha(root / rel) for rel in LLVM_FILES if (root / rel).is_file()},
            'resourceHeaders': tree_sha(root / 'lib/clang' / major / 'include'),
        }
    if msvc is None:
        msvc, sdk, sdk_version = discover_msvc_sdk(clang23)
    msvc, sdk = Path(msvc), Path(sdk)
    ver, upd = stl_version(msvc)
    record['msvc'] = {
        'toolsVersion': msvc.name,
        'stlVersion': ver,
        'stlUpdate': upd,
        'include': tree_sha(msvc / 'include'),
        'libX64': tree_sha(msvc / 'lib/x64', ('*.lib',)),
    }
    record['windowsSdk'] = {
        'version': sdk_version,
        'includeUcrt': tree_sha(sdk / 'Include' / sdk_version / 'ucrt'),
        'includeUm': tree_sha(sdk / 'Include' / sdk_version / 'um'),
        'includeShared': tree_sha(sdk / 'Include' / sdk_version / 'shared'),
        'libUcrtX64': tree_sha(sdk / 'Lib' / sdk_version / 'ucrt/x64', ('*.lib',)),
        'libUmX64': tree_sha(sdk / 'Lib' / sdk_version / 'um/x64', ('*.lib',)),
    }
    return record, {'msvc': msvc, 'sdk': sdk, 'sdkVersion': sdk_version}


def identity(lock):
    """Toolchain identity hash for the simulation identity (canonical JSON of the lock
    without the human-readable version lines)."""
    clean = json.loads(json.dumps(lock))
    for v in clean.get('llvm', {}).values():
        v.pop('versionLine', None)
    return sha256(json.dumps(clean, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def file_problems(root, files, limit=5):
    """Listed files (relative POSIX path -> SHA-256) that are missing or differ below root."""
    problems = []
    for rel, expected in files.items():
        path = Path(root) / rel
        if not path.is_file():
            problems.append(f'missing {rel}')
        elif file_sha(path) != expected:
            problems.append(f'differs {rel}')
        if len(problems) >= limit:
            break
    return problems


def pinned_files():
    return json.loads(FILES.read_text(encoding='utf-8')) if FILES.is_file() else None


def pinned_locations(lock, clang):
    """v0.1.12-online-test: clang's driver picks the newest installed MSVC tools and Windows SDK. When
    the pinned versions are installed beside newer ones, use the pinned ones (verified below).
    VENOM_WINSDK_ROOT names a Windows Kits/10 folder the installer unpacked from Microsoft's packages;
    it is used instead of the installed SDK. With the pinned file lists, the first MSVC folder whose
    listed files all match is chosen (another instance may carry extra optional components)."""
    msvc, sdk, sdk_version = discover_msvc_sdk(clang)
    want_msvc, want_sdk = lock['msvc']['toolsVersion'], lock['windowsSdk']['version']
    pins = pinned_files()
    candidates = [Path(msvc).parent / want_msvc]
    # Other Visual Studio installations (Build Tools, Community, ...) of the same major layout.
    for root in (Path('C:/Program Files/Microsoft Visual Studio'),
                 Path('C:/Program Files (x86)/Microsoft Visual Studio'), Path('C:/')):
        if root.is_dir():
            candidates += sorted(root.glob(f'*/*/VC/Tools/MSVC/{want_msvc}')) + sorted(root.glob(f'*/VC/Tools/MSVC/{want_msvc}'))
    usable = [c for c in candidates if (c / 'include/yvals_core.h').is_file() and (c / 'lib/x64').is_dir()]
    if pins:
        usable = [c for c in usable if not file_problems(c, pins['msvc']['files'], 1)] or usable
    if usable:
        msvc = usable[0]
    override = os.environ.get('VENOM_WINSDK_ROOT')
    if override:
        sdk = Path(override)
    if (Path(sdk) / 'Include' / want_sdk / 'ucrt').is_dir() and (Path(sdk) / 'Lib' / want_sdk / 'um/x64').is_dir():
        sdk_version = want_sdk
    return msvc, sdk, sdk_version


def verify(clang23, clang22, lock_path=DEFAULT_LOCK, msvc=None, sdk=None, sdk_version=None):
    lock = json.loads(Path(lock_path).read_text(encoding='utf-8'))
    if msvc is None:
        msvc, sdk, sdk_version = pinned_locations(lock, clang23)
    actual, where = describe(clang23, clang22, msvc, sdk, sdk_version)
    problems = []

    def cmp(path, a, b):
        if a != b:
            problems.append(f'{path}: expected {b!r}, found {a!r}')

    for key in ('clang23', 'clang22'):
        exp, act = lock['llvm'][key], actual['llvm'][key]
        cmp(f'llvm.{key}.version', act['version'], exp['version'])
        for rel, h in exp['files'].items():
            cmp(f'llvm.{key}.{rel}', act['files'].get(rel), h)
        cmp(f'llvm.{key}.resourceHeaders', act['resourceHeaders'], exp['resourceHeaders'])
    pins = pinned_files()
    for section in ('msvc', 'windowsSdk'):
        for k, v in lock[section].items():
            if pins and isinstance(v, dict) and 'sha256' in v:
                continue  # whole-folder hashes are replaced by the pinned file lists below
            cmp(f'{section}.{k}', actual[section].get(k), v)
    if pins:
        if pins.get('lockSha256') != file_sha(lock_path):
            problems.append('venom-toolchain-files.json does not belong to this toolchain lock')
        problems += [f'msvc: {p}' for p in file_problems(where['msvc'], pins['msvc']['files'])]
        problems += [f'windowsSdk: {p}' for p in file_problems(where['sdk'], pins['windowsSdk']['files'])]
    if problems:
        raise SystemExit('Refusing the online (deterministic) build: the toolchain is not the '
                         'pinned one. Venom Online needs Microsoft C++ Build Tools '
                         f"{lock['msvc']['toolsVersion']} (Visual Studio 2022 17.14) and Windows SDK "
                         f"{lock['windowsSdk']['version']} installed (newer versions may stay installed "
                         'beside them).\n  ' + '\n  '.join(problems))
    flags = [
        '-Xmicrosoft-visualc-tools-root', Path(where['msvc']).as_posix(),
        '-Xmicrosoft-windows-sdk-root', Path(where['sdk']).as_posix(),
        '-Xmicrosoft-windows-sdk-version', where['sdkVersion'],
    ]
    return {'identity': identity(lock), 'pinFlags': flags, 'msvc': str(where['msvc']),
            'sdk': str(where['sdk']), 'sdkVersion': where['sdkVersion']}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('mode', choices=('record', 'verify'))
    ap.add_argument('--clang23', type=Path, required=True)
    ap.add_argument('--clang22', type=Path, required=True)
    ap.add_argument('--lock', type=Path, default=DEFAULT_LOCK)
    ap.add_argument('--out', type=Path)
    a = ap.parse_args()
    if a.mode == 'record':
        record, _ = describe(a.clang23, a.clang22)
        text = json.dumps(record, indent=2) + '\n'
        (a.out.write_text(text, encoding='utf-8') if a.out else sys.stdout.write(text))
        print('identity', identity(record), file=sys.stderr)
    else:
        result = verify(a.clang23, a.clang22, a.lock)
        print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()

"""Venom Online (v0.1.12-online-test): build libsodium 1.0.22 from the package's verified source subset
(native/online/libsodium-1.0.22, hash-locked in native/online/online-source-lock.json) as a
deterministic, CRT-neutral x64 static library with the pinned LLVM 23.1.4 clang-cl, and refuse a
library that differs from the pinned SHA-256.

  python -I -B venom_libsodium.py --src <libsodium-1.0.22 root> --out <new dir> --llvm-bin <LLVM 23.1.4 bin>

This is venom-online/crypto/scripts/build_libsodium.py (the script that produced the pinned library,
SHA-256 8de0dc54...) with one change: the LLVM bin folder is an argument and its clang-cl.exe /
llvm-lib.exe are checked against the toolchain lock instead of a fixed research path. Flags, defines,
source order and archive member names are unchanged, so the library is byte-identical to the pin.

Flags: the official MSVC project's configuration (vs2022 libsodium.props + Release/x64 props):
SODIUM_STATIC, NATIVE_LITTLE_ENDIAN, _CRT_SECURE_NO_WARNINGS, NDEBUG, /O2, SSE2 baseline (AVX2/AVX-512/
AES-NI code is compiled per function with clang target attributes and chosen at run time by
libsodium's CPU detection). Determinism: /Brepro, no debug info, file prefix maps for the source and
output roots, sorted inputs, llvm-lib (no member timestamps). CRT: /MT macros + /Zl. The source tree
is only read; nothing is executed from it.
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

PACKAGE = Path(__file__).resolve().parent
LIBSODIUM_SHA256 = '24a0939be52079f324a81ed757900356da5c08b212da80a5939114c34cc58366'
DEFINES = ['SODIUM_STATIC', 'NATIVE_LITTLE_ENDIAN', '_CRT_SECURE_NO_WARNINGS', 'NDEBUG',
           'WIN32', '_WIN32', 'WIN64', '_WIN64', '_LIB', 'UNICODE', '_UNICODE']
FLAGS = ['/nologo', '/c', '/O2', '/Oy-', '/MT', '/Zl', '/Brepro', '/W0', '/GS', '/Gy',
         '--target=x86_64-pc-windows-msvc', '-fno-ident']


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def pinned_tools(llvm_bin):
    """clang-cl.exe is the clang driver binary (same bytes as clang.exe); llvm-lib.exe is pinned too."""
    lock = json.loads((PACKAGE / 'venom-toolchain-lock.json').read_text(encoding='utf-8'))
    files = lock['llvm']['clang23']['files']
    llvm_bin = Path(llvm_bin)
    clang_cl, llvm_lib = llvm_bin / 'clang-cl.exe', llvm_bin / 'llvm-lib.exe'
    for path, want in ((clang_cl, files['bin/clang.exe']), (llvm_lib, files['bin/llvm-lib.exe'])):
        got = sha(path) if path.is_file() else 'missing'
        if got != want:
            raise SystemExit(f'Refusing libsodium build: {path} is not the pinned LLVM 23.1.4 tool '
                             f'({got} != {want})')
    return clang_cl, llvm_lib


def build(src, out, llvm_bin, jobs):
    src = Path(src).resolve()
    out = Path(out).resolve()
    if out.exists() and any(out.iterdir()):
        raise SystemExit(f'{out} exists and is not empty')
    clang_cl, llvm_lib = pinned_tools(llvm_bin)
    lsrc = src / 'src/libsodium'
    inc_out, obj_out, lib_out = out / 'include', out / 'obj', out / 'lib'
    for d in (inc_out, obj_out, lib_out):
        d.mkdir(parents=True, exist_ok=True)
    for h in sorted((lsrc / 'include').rglob('*.h')):
        rel = h.relative_to(lsrc / 'include')
        if rel.parts[:2] == ('sodium', 'private'):
            continue
        (inc_out / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(h, inc_out / rel)
    shutil.copyfile(src / 'builds/msvc/version.h', inc_out / 'sodium/version.h')
    gen = out / 'gen-include'
    (gen / 'sodium').mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src / 'builds/msvc/version.h', gen / 'sodium/version.h')
    shutil.copyfile(src / 'builds/msvc/version.h', gen / 'version.h')

    sources = sorted(p.relative_to(lsrc).as_posix() for p in lsrc.rglob('*.c'))
    base = [str(clang_cl)] + FLAGS + [f'/D{d}' for d in DEFINES]
    base += [f'/I{gen}', f'/I{lsrc / "include"}', f'/I{lsrc / "include/sodium"}']
    base += [f'/clang:-ffile-prefix-map={src.as_posix()}=/libsodium-1.0.22',
             f'/clang:-ffile-prefix-map={str(src)}=/libsodium-1.0.22',
             f'/clang:-ffile-prefix-map={out.as_posix()}=/build',
             f'/clang:-ffile-prefix-map={str(out)}=/build']

    def compile_one(rel):
        o = obj_out / (rel.replace('/', '__')[:-2] + '.obj')
        r = subprocess.run(base + [str(lsrc / rel), f'/Fo{o}'], capture_output=True, text=True,
                           cwd=str(out))
        return rel, o, r.returncode, (r.stdout + r.stderr).strip()

    objs = []
    with cf.ThreadPoolExecutor(jobs) as ex:
        for rel, o, rc, log in ex.map(compile_one, sources):
            if rc != 0:
                raise SystemExit(f'libsodium compile failed: {rel}\n{log}')
            objs.append(str(o))
    objs = sorted(objs)
    rsp = out / 'lib.rsp'
    rsp.write_text('\n'.join(Path(o).name for o in objs) + '\n')
    lib = lib_out / 'libsodium.lib'
    r = subprocess.run([str(llvm_lib), '/nologo', '/machine:x64', '/out:../lib/libsodium.lib', f'@{rsp}'],
                       capture_output=True, text=True, cwd=str(obj_out))
    if r.returncode != 0:
        raise SystemExit(f'llvm-lib failed: {r.stdout}{r.stderr}')
    got = sha(lib)
    receipt = {
        'sources': len(sources),
        'clangCl': str(clang_cl), 'clangClSha256': sha(clang_cl),
        'llvmLib': str(llvm_lib), 'llvmLibSha256': sha(llvm_lib),
        'flags': FLAGS, 'defines': DEFINES,
        'librarySha256': got, 'pinnedSha256': LIBSODIUM_SHA256, 'matchesPin': got == LIBSODIUM_SHA256,
    }
    (out / 'libsodium-build-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
    if got != LIBSODIUM_SHA256:
        raise SystemExit(f'libsodium.lib {got} differs from the pin {LIBSODIUM_SHA256}: not used')
    print(f'libsodium.lib built from {len(sources)} sources and matches the pin {LIBSODIUM_SHA256}',
          flush=True)
    return lib


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--src', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--llvm-bin', required=True)
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    a = ap.parse_args()
    build(a.src, a.out, a.llvm_bin, a.jobs)


if __name__ == '__main__':
    sys.exit(main())

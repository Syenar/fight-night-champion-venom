"""Build the game's own part of Venom on the player's PC, without any Microsoft build tools.

The translated game files (made here from the player's own default.xex and TU2) are compiled with the
LLVM compiler in this release and the small headers in guest-kit, then placed in the release's prebuilt
executable (venom_title_image.py). The result has the release executable's exact SHA-256 on every PC.
The same recipe makes the release itself (build-prebuilt.py).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from hashlib import file_digest
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

PACKAGE = Path(__file__).resolve().parent
sys.path.insert(0, str(PACKAGE))
import venom_title_image

# Objects must be identical on every PC and in every folder: all source paths are relative to the title
# folder, and no debug information or host CPU option is used.
FLAGS = ('--driver-mode=g++ --target=x86_64-pc-windows-msvc -fms-compatibility-version=19.44.35207 -nostdinc '
         '-DNOMINMAX -DREXGLUE_ENABLE_PERF_COUNTERS -DREXGLUE_ENABLE_PROFILING -mssse3 -msse4.1 -O2 -DNDEBUG '
         '-std=gnu++23 -D_DLL -D_MT -fasync-exceptions -ffp-contract=off -fno-math-errno '
         '-mno-incremental-linker-compatible').split()
GENERATED = 'project/generated/default'


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def compile_arguments(clang, resource):
    kit = PACKAGE / 'guest-kit'
    includes = [f'-I{(kit / name).as_posix()}' for name in ('std', 'include', 'include/simde')]
    return [str(clang), *FLAGS, *includes, '-isystem', resource.as_posix(), f'-I{GENERATED}']


def compile_guest(work, clang, resource, jobs):
    """Compile every generated file of work/project/generated/default into work/objects."""
    sources = sorted((work / GENERATED).glob('*.cpp'))
    objects = work / 'objects'
    temporary = work / 'temp'
    for folder in (objects, temporary):
        folder.mkdir(exist_ok=True)
    env = {k: v for k, v in os.environ.items()
           if k.upper() not in ('CL', '_CL_', 'INCLUDE', 'LIB', 'CPATH', 'CPLUS_INCLUDE_PATH', 'CCC_OVERRIDE_OPTIONS')}
    env.update(TEMP=str(temporary), TMP=str(temporary))
    base = compile_arguments(clang, resource)

    def one(source):
        target = f'objects/{source.name}.obj'
        done = subprocess.run([*base, '-c', f'{GENERATED}/{source.name}', '-o', target], cwd=work, env=env,
                              stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding='utf-8',
                              errors='replace')
        if done.returncode:
            raise RuntimeError(f'The compiler stopped with code {done.returncode} on {source.name}:\n'
                               f'{done.stderr[-4000:]}')

    print(f'Compiling {len(sources)} game files ({jobs} at a time).', flush=True)
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = [pool.submit(one, source) for source in sources]
        for count, future in enumerate(as_completed(futures), 1):
            try:
                future.result()
            except Exception:
                for pending in futures:
                    pending.cancel()
                raise
            if count % 25 == 0 or count == len(futures):
                print(f'{count}/{len(futures)} compiled', flush=True)
    return sources


def build(prebuilt, generated, work, jobs):
    record = json.loads((prebuilt / 'prebuilt.json').read_text(encoding='utf-8'))
    work.mkdir(parents=True, exist_ok=False)
    (work / 'project/generated').mkdir(parents=True)
    shutil.copytree(generated, work / GENERATED)
    subprocess.run([sys.executable, '-B', '-c',
                    'import runpy,sys; script=sys.argv.pop(1); sys.argv[0]=script; '
                    'runpy.run_path(script,run_name="__main__")',
                    str(PACKAGE / 'apply-author-hooks.py'), str(work / GENERATED), '--m04'], check=True)
    compiler = prebuilt / 'compiler'
    sources = compile_guest(work, compiler / 'clang.exe', compiler / 'include', jobs)
    receipt = dict(record['titleReceipt'])
    local = {}
    for source in sources:
        target = work / 'objects' / (source.name + '.obj')
        local[source.name] = {'source': str(source), 'sourceSha256': digest(source),
                              'object': str(target), 'objectSha256': digest(target)}
    print('Finishing the game executable.', flush=True)
    title = work / 'venom_fnc_tu2_dlc.exe'
    receipt['titleSha256'] = venom_title_image.finish(prebuilt / 'title', work / 'objects', title)
    for name, expected in receipt['runtimeFiles'].items():
        shutil.copyfile(prebuilt / 'engine' / name, work / name)
        if digest(work / name) != expected:
            raise ValueError(f'{name} was not copied correctly.')
    # The parts linked on the release PC keep their release hashes; they are not present as files here.
    receipt['compiledObjects'] = [local[item['file']] if item['file'] in local else
                                  {'prebuilt': True, **item} for item in record['titleObjects']]
    receipt['prebuiltSha256'] = digest(prebuilt / 'prebuilt.json')
    (work / 'build-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(f'Built {title} with SHA-256 {receipt["titleSha256"]}', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prebuilt', type=Path, required=True)
    parser.add_argument('--generated', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=4)
    a = parser.parse_args()
    build(a.prebuilt.resolve(), a.generated.resolve(), a.output.resolve(), a.jobs)

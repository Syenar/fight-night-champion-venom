"""Release PC only: make native/prebuilt, the ready-made parts that let players install without Microsoft's
C++ Build Tools or Windows SDK.

Input: a finished --online source build of this exact release (Build-Install-Venom.py with --sdk-checkout,
--clang23, ... on the release PC). Output: a fresh prebuilt folder:
  engine/    rexgluerd.exe, the three engine DLLs and fnc_content.exe of that build
  compiler/  LLVM's clang.exe and the compiler headers the game files use
  title/     the linked game executable with every game-derived byte blank (venom_title_image.py)
  runtime/   Microsoft's own signed Visual C++ runtime installer
  prebuilt.json  hashes of all of the above and the release's build receipts
No game code, game data or generated title source is written to it.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import venom_code_hash
import venom_guest_build as guest
import venom_title_image
from venom_guest_build import GENERATED, PACKAGE, digest

TITLE = 'venom_fnc_tu2_dlc.exe'
RUNTIME = ('rexruntimerd.dll', 'rexgpu-xenosrd.dll', 'TracyClientrd.dll')


def load(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def run(command, cwd):
    done = subprocess.run([str(x) for x in command], cwd=cwd, capture_output=True, text=True, errors='replace')
    if done.returncode:
        raise RuntimeError(f'{Path(command[0]).name} failed:\n{done.stderr[-6000:]}')
    return done.stdout


def compiler_headers(work, clang, resource):
    """The compiler headers the game files include (the full set is 17 MB, mostly for other CPUs)."""
    names = set()
    sources = sorted((work / GENERATED).glob('*.cpp'))
    for source in (sources[0], sources[-1], sources[len(sources) // 2]):
        run([*guest.compile_arguments(clang, resource), '-H', '-fsyntax-only',
                    f'{GENERATED}/{source.name}', '-Xclang', '-header-include-file', '-Xclang',
                    str(work / 'headers.txt')], work)
    root = resource.as_posix().lower() + '/'
    for line in (work / 'headers.txt').read_text(encoding='utf-8').splitlines():
        path = Path(line.lstrip('. ').replace('\\\\', '\\')).as_posix()
        if path.lower().startswith(root):
            names.add(path[len(root):])
    if not names:
        raise ValueError('No compiler headers found')
    return sorted(names)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--build', type=Path, required=True, help='Output folder of the finished source build.')
    p.add_argument('--clang23', type=Path, required=True)
    p.add_argument('--clang22', type=Path, required=True)
    p.add_argument('--vc-redist', type=Path, required=True, help="Microsoft's vc_redist.x64.exe.")
    p.add_argument('--work', type=Path, required=True, help='Fresh private work folder.')
    p.add_argument('--output', type=Path, required=True, help='Fresh prebuilt folder (native/prebuilt).')
    p.add_argument('--jobs', type=int, default=max(2, (os.cpu_count() or 2)))
    a = p.parse_args()
    for name, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, name, value.resolve())
    if a.output.exists() or a.work.exists():
        raise ValueError('Choose fresh --work and --output folders.')
    old = a.build / 'title'
    receipt, sdk = load(old / 'build-receipt.json'), load(a.build / 'sdk/sdk-build-receipt.json')
    helper = load(a.build / 'content-tool/content-tool-receipt.json')
    profile = load(PACKAGE / 'title-build-profile.json')
    if not (receipt['deterministic'] and sdk['deterministic']):
        raise ValueError('The source build must be an --online build.')
    for name in ('src/main.cpp', 'src/fnc_hooks.cpp', 'src/fnc_dlc_unlock.cpp'):
        if digest(PACKAGE / name) != digest(old / 'project' / name):
            raise ValueError(f'The source build is not of this release: {name} differs')
    if sdk['patchLockSha256'] != digest(PACKAGE.parent / 'sdk/sdk-source-lock.json') or \
            helper['SourceSha256'] != digest(PACKAGE.parent / 'content-tool/fnc_content.cpp') or \
            receipt['hookSpecSha256'] != digest(PACKAGE / 'author-hook-transforms.json') or \
            receipt['manifestSha256'] != digest(PACKAGE / 'venom_fnc_canonical_tu2_manifest.toml'):
        raise ValueError('The source build is not of this release')
    for item in receipt['compiledObjects']:
        if digest(Path(item['object'])) != item['objectSha256']:
            raise ValueError('The source build changed after it was made')

    # 1. The game files, compiled exactly as on a player's PC: with the trimmed compiler of the release.
    (a.work / 'project/generated').mkdir(parents=True)
    shutil.copytree(old / GENERATED, a.work / GENERATED)
    clang = a.clang23.with_name('clang.exe')
    resource = a.clang23.parent.parent / 'lib/clang/23/include'
    compiler = a.output / 'compiler'
    compiler.mkdir(parents=True)
    shutil.copyfile(clang, compiler / 'clang.exe')
    for name in compiler_headers(a.work, clang, resource):
        (compiler / 'include' / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(resource / name, compiler / 'include' / name)
    guest.compile_guest(a.work, compiler / 'clang.exe', compiler / 'include', a.jobs)

    # 2. The log functions the game files call, compiled like the release's other host files.
    log_source = PACKAGE / 'guest-kit/host/venom_guest_log.cpp'
    log_object = a.work / 'objects-host/venom_guest_log.cpp.obj'
    log_object.parent.mkdir()
    response = (old / 'responses/218-rex_app.cpp.rsp').read_text(encoding='utf-8')
    response, count = re.subn(r'-Xclang -object-file-name=\S+ -o "[^"]+" -c "[^"]+"',
                              f'-Xclang -object-file-name={log_object.name} "-ffile-prefix-map='
                              f'{PACKAGE.as_posix()}=/venom/title" -o "{log_object.as_posix()}" '
                              f'-c "{log_source.as_posix()}"', response)
    if count != 1:
        raise ValueError('Unexpected compile response')
    (a.work / 'log.rsp').write_text(response, encoding='utf-8')
    run([a.clang23, '@' + (a.work / 'log.rsp').as_posix()], old)

    # 3. The reference link: the source build's link with these objects and both maps.
    objects = a.work / 'objects'
    link = (old / 'responses/link.rsp').read_text(encoding='utf-8')

    def replace(match):
        name = match.group(1)
        if '-venom_fnc_canonical' in name:
            return f'"objects/{name.split("-", 1)[1]}"'
        shutil.copyfile(old / 'objects' / name, a.work / 'objects-host' / name)
        return f'"objects-host/{name}"'
    link = re.sub(r'"objects/([^"]+\.obj)"', replace, link)
    library = ' "../sdk/runtime/source/out/win-amd64/rexruntimerd.lib"'
    if link.count(library) != 1:
        raise ValueError('Unexpected link response')
    link = link.replace(library, f' "objects-host/{log_object.name}"{library}')
    link = link.replace('"../sdk/', f'"{a.build.as_posix()}/sdk/')
    (a.work / 'link.rsp').write_text(link.rstrip() + ' -Xlinker /lldmap:lld.map -Xlinker /map:symbols.map\n',
                                     encoding='utf-8')
    run([a.clang22, '@link.rsp'], a.work)

    # 4. Blank the game-derived bytes, and prove that a player's PC gets the same file back.
    image = venom_title_image.prepare(a.work / TITLE, a.work / 'lld.map', a.work / 'symbols.map', objects,
                                      a.output / 'title')
    finished = venom_title_image.finish(a.output / 'title', objects, a.work / 'finished.exe')
    if finished != digest(a.work / TITLE):
        raise ValueError('The finished executable differs from the linked one')

    # 5. Engine files, runtime installer and receipts.
    engine = a.output / 'engine'
    engine.mkdir()
    bundle, tools = Path(sdk['runtimeBundle']), Path(helper['ToolRoot'])
    for source, expected in ((Path(sdk['cli']), sdk['cliSha256']),
                             *((bundle / n, sdk['dllSha256'][n]) for n in RUNTIME),
                             (tools / 'fnc_content.exe', helper['ToolFiles']['fnc_content.exe'])):
        shutil.copyfile(source, engine / source.name)
        if digest(engine / source.name) != expected:
            raise ValueError(f'{source.name} differs from its build receipt')
    (a.output / 'runtime').mkdir()
    shutil.copyfile(a.vc_redist, a.output / 'runtime/vc_redist.x64.exe')

    host = {Path(x['source']).name: x for x in receipt['compiledObjects']}
    items, code = [], {}
    for entry in profile['objects']:
        name = entry['file']
        path = objects / f'{name}.obj' if entry['kind'] == 'generated' else Path(host[name]['object'])
        source = a.work / GENERATED / name if entry['kind'] == 'generated' else Path(host[name]['source'])
        items.append({'file': name, 'kind': entry['kind'], 'sourceSha256': digest(source),
                      'objectSha256': digest(path)})
    items_log = {'file': log_object.name[:-4], 'sourceSha256': digest(log_source), 'objectSha256': digest(log_object)}
    from concurrent.futures import ProcessPoolExecutor
    paths = [*sorted(objects.glob('*.obj')), *sorted(log_object.parent.glob('*.obj'))]
    with ProcessPoolExecutor(max_workers=min(a.jobs, 61)) as pool:
        for path, result in zip(paths, pool.map(venom_code_hash.object_code_hash, map(str, paths), chunksize=4)):
            code[path.name] = result['sha256']
    from hashlib import sha256
    title_receipt = {k: receipt[k] for k in ('inputs', 'sdkLibraries', 'runtimeFiles', 'compilers', 'manifestSha256',
                                             'partitionSeedSha256', 'hookSpecSha256', 'buildProfileSha256',
                                             'deterministic', 'toolchainIdentity')}
    title_receipt.update(
        titleSha256=finished, runtimeTested=False, guestLogObject=items_log,
        simulationObjectCodeSha256=sha256(''.join(f'{k}={code[k]}\n' for k in sorted(code)).encode()).hexdigest(),
        titleImageCode=venom_code_hash.image_code_hash(a.work / TITLE))
    sdk_receipt = {k: sdk[k] for k in ('origin', 'revision', 'submodules', 'patchLockSha256', 'sourceOnly',
                                       'deterministic', 'toolchainIdentity', 'venomOnline', 'onlineSourceLockSha256',
                                       'buildPassed', 'runtimeTested', 'gameLaunched', 'compilers', 'cliSha256',
                                       'dllSha256')}
    abi = {}
    for key, name in (('sdk', 'sdk-abi-receipt.json'), ('contentTool', 'content-helper-abi-receipt.json')):
        abi[key] = load(a.build / name)
    files = {x.relative_to(a.output).as_posix(): {'bytes': x.stat().st_size, 'sha256': digest(x)}
             for x in sorted(a.output.rglob('*')) if x.is_file()}
    record = {'format': 1, 'version': load(PACKAGE.parent / 'installer/venom-release.json')['version'],
              'titleReceipt': title_receipt, 'titleObjects': items, 'sdkReceipt': sdk_receipt,
              'contentToolReceipt': {k: helper[k] for k in ('SourceSha256', 'BuildProfileSha256', 'Compiler')},
              'abi': abi, 'files': files}
    text = json.dumps(record, indent=1) + '\n'
    if str(a.build).lower().replace('\\', '\\\\') in text.lower() or a.build.as_posix().lower() in text.lower():
        raise ValueError('A private folder name would be published in prebuilt.json')
    (a.output / 'prebuilt.json').write_text(text, encoding='utf-8')
    print(json.dumps({'titleSha256': finished, 'prebuiltSha256': digest(a.output / 'prebuilt.json'),
                      'bytes': sum(x['bytes'] for x in files.values()), 'files': len(files)}, indent=1))


if __name__ == '__main__':
    main()

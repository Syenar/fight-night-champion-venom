"""Build the pinned, patched ReXGlue SDK from Git objects only (no game inputs)."""

import argparse
from hashlib import file_digest, sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile


PACKAGE = Path(__file__).resolve().parent


def digest(path, normalized=False):
    if normalized:
        return sha256(path.read_bytes().replace(b'\r\n', b'\n')).hexdigest()
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def durable(path, data):
    if isinstance(data, str):
        data = data.encode('utf-8')
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('wb') as stream:
        stream.write(data)
        stream.flush()
        os.fsync(stream.fileno())
    require(path.read_bytes() == data, f'Write verification failed: {path}')


def save(path, value):
    durable(path, json.dumps(value, indent=2) + '\n')


def git(repository, *args):
    return ['git', '-c', f'safe.directory={repository.as_posix()}', '-C', str(repository), *args]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--upstream',
        type=Path,
        required=True,
        help=('Local SDK Git checkout with the locked submodule Git objects; working files are '
         'never copied.'),
    )
    parser.add_argument(
        '--output',
        type=Path,
        required=True,
        help='Fresh output directory on a local build volume.',
    )
    parser.add_argument(
        '--clang23',
        type=Path,
        required=True,
        help='LLVM23.1.4 clang++.exe for runtime/CLI.',
    )
    parser.add_argument('--clang22', type=Path, required=True, help='LLVM22.1.8 clang++.exe for GPU.')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument(
        '--deterministic',
        action='store_true',
        help=('Venom Online M0.4 deterministic profile (required for online fights): verify the '
              'pinned LLVM/MSVC/Windows SDK toolchain (venom-toolchain-lock.json) and refuse any '
              'other, apply the venom-m04 patch layer, and configure with '
              'VENOM_DETERMINISTIC_PROFILE, SOURCE_DATE_EPOCH and explicit MSVC/SDK roots. '
              'v0.1.12-online-test: also applies the runtime venom-online patch layer, stages the '
              'hash-locked online libraries (native/online) into the runtime source and builds the '
              'pinned libsodium.lib (refused unless it matches the pin).'),
    )
    parser.add_argument(
        '--stage-only',
        action='store_true',
        help='Verify and export sources without configuring or compiling.',
    )
    parser.add_argument(
        '--configure-only',
        action='store_true',
        help='Stage and configure both stacks without compiling.',
    )
    arguments = parser.parse_args()
    require(arguments.jobs > 0, '--jobs must be positive')
    require(
        not (arguments.stage_only and arguments.configure_only),
        'Choose only one staging/configuration mode',
    )
    for name in ('upstream', 'output', 'clang23', 'clang22'):
        setattr(arguments, name, getattr(arguments, name).resolve())
    require(
        not arguments.output.exists(),
        f'Output already exists; retain it and choose a fresh namespace: {arguments.output}',
    )
    lock_path = PACKAGE / 'sdk-source-lock.json'
    lock = json.loads(lock_path.read_text(encoding='utf-8'))
    versions = {}
    for name, expected in (('clang23', '23.1.4'), ('clang22', '22.1.8')):
        compiler = getattr(arguments, name)
        version = subprocess.check_output([str(compiler), '--version'], text=True).splitlines()[0]
        require(f'clang version {expected} ' in version, f'Expected LLVM {expected}: {version}')
        require(compiler.with_name('clang.exe').is_file(), f'Missing C compiler beside {compiler}')
        versions[name] = version
    toolchain = None
    if arguments.deterministic:
        sys.path.insert(0, str(PACKAGE))
        import venom_toolchain  # sibling module: native/sdk/venom_toolchain.py

        toolchain = venom_toolchain.verify(arguments.clang23, arguments.clang22)
        print(f"deterministic: pinned toolchain verified, identity {toolchain['identity']}", flush=True)
    for stack_name, stack_lock in lock['stacks'].items():
        patch = PACKAGE / stack_lock['patch']
        require(digest(patch) == stack_lock['patchSha256'], f'Patch hash mismatch: {patch}')
        if arguments.deterministic:
            m04 = stack_lock['m04']
            require(digest(PACKAGE / m04['patch']) == m04['patchSha256'],
                    f"M0.4 patch hash mismatch: {m04['patch']}")
            if 'online' in stack_lock:
                online_layer = stack_lock['online']
                require(digest(PACKAGE / online_layer['patch']) == online_layer['patchSha256'],
                        f"Venom Online patch hash mismatch: {online_layer['patch']}")
        for name, expected in stack_lock.get('overlayFiles', {}).items():
            require(digest(PACKAGE / stack_name / name) == expected, f'Overlay hash mismatch: {name}')
    online_root = PACKAGE.parent / 'online'
    online_lock = None
    if arguments.deterministic:
        # v0.1.12-online-test: every online library and libsodium source file is hash-locked.
        online_lock_path = PACKAGE.parent / lock['onlineSourceLock']
        require(digest(online_lock_path) == lock['onlineSourceLockSha256'],
                'Venom Online source lock hash mismatch')
        online_lock = json.loads(online_lock_path.read_text(encoding='utf-8'))
        for rel, expected in online_lock['files'].items():
            require(digest(online_root / rel) == expected, f'Venom Online source hash mismatch: {rel}')
        print(f"deterministic: {len(online_lock['files'])} Venom Online source files verified", flush=True)
    pins = {'': lock['revision'], **lock['submodules']}
    for submodule_path, revision in pins.items():
        result = subprocess.run(
            git(arguments.upstream / submodule_path, 'cat-file', '-e', revision + '^{tree}'),
            capture_output=True,
        )
        require(
            result.returncode == 0,
            f'Missing pinned Git object {revision} in {arguments.upstream / submodule_path}',
        )
    arguments.output.mkdir(parents=True)
    temp = arguments.output / 'temp'
    temp.mkdir()
    child_environment = dict(os.environ, TEMP=str(temp), TMP=str(temp))
    if arguments.deterministic:
        # Fixed configure-time timestamp (REXGLUE_BUILD_TIMESTAMP, UTC) for reproducible output.
        child_environment['SOURCE_DATE_EPOCH'] = str(lock['m04SourceDateEpoch'])
    commands = []

    def execute(command, log_path, working_directory=None):
        commands.append(
            {
                'argv': [str(argument) for argument in command],
                'cwd': str(working_directory) if working_directory else None,
                'log': str(log_path),
            },
        )
        save(arguments.output / 'commands.json', commands)
        with log_path.open('wb') as stream:
            completed_process = subprocess.run(
                [str(argument) for argument in command],
                cwd=working_directory,
                env=child_environment,
                stdout=stream,
                stderr=subprocess.STDOUT,
            )
            stream.flush()
            os.fsync(stream.fileno())
        require(
            completed_process.returncode == 0,
            f'Command exited{completed_process.returncode}; retain evidence: {log_path}',
        )

    def export(repository, revision, destination_root, archive_path):
        with archive_path.open('wb') as stream:
            subprocess.run(
                git(repository, 'archive', '--format=tar', revision),
                stdout=stream,
                env=child_environment,
                check=True,
            )
            stream.flush()
            os.fsync(stream.fileno())
        with tarfile.open(archive_path) as archive_contents:
            archive_contents.extractall(destination_root, filter='data')
        archive_path.unlink()
        subprocess.run(
            ['git', 'init', str(destination_root)],
            env=child_environment,
            check=True,
            capture_output=True,
        )
        objects = subprocess.check_output(
            git(repository, 'rev-parse', '--path-format=absolute', '--git-path', 'objects'),
            text=True,
        ).strip(
        )
        durable(destination_root / '.git/objects/info/alternates', Path(objects).as_posix() + '\n')
        subprocess.run(
            git(destination_root, 'update-ref', '--no-deref', 'HEAD', revision),
            env=child_environment,
            check=True,
            capture_output=True,
        )
    source_directories = {}
    for stack_name in ('runtime', 'gpu'):
        stack_lock = lock['stacks'][stack_name]
        stack_root = arguments.output / stack_name
        source_root = stack_root / 'source'
        source_root.mkdir(parents=True)
        export(arguments.upstream, lock['revision'], source_root, stack_root / 'sdk.tar')
        for submodule_index, (submodule_path, revision) in enumerate(lock['submodules'].items()):
            destination_root = source_root / submodule_path
            destination_root.mkdir(parents=True, exist_ok=True)
            export(
                arguments.upstream / submodule_path,
                revision,
                destination_root,
                stack_root / f'submodule-{submodule_index}.tar',
            )
        for rel in stack_lock['symlinksToMaterialize']:
            path = source_root / rel
            if path.is_symlink():
                target = path.resolve(strict=True)
                require(
                    target.is_relative_to(source_root),
                    f'Symlink target escapes source tree: {rel}',
                )
                content = target.read_bytes()
                path.unlink()
                durable(path, content)
        patch = PACKAGE / stack_lock['patch']
        execute(
            ['git', '-c', 'core.autocrlf=false', '-C', source_root, 'apply', '--check', patch],
            stack_root / 'patch-check.log',
        )
        execute(
            ['git', '-c', 'core.autocrlf=false', '-C', source_root, 'apply', patch],
            stack_root / 'patch-apply.log',
        )
        for entry in stack_lock['files']:
            require(
                digest(source_root / entry['path'], normalized=True) == entry['afterSha256'],
                f"Patched source hash mismatch: {stack_name}/{entry['path']}",
            )
        if arguments.deterministic:
            m04 = stack_lock['m04']
            for step in ('--check', None):
                execute(
                    ['git', '-c', 'core.autocrlf=false', '-C', source_root, 'apply',
                     *( [step] if step else [] ), PACKAGE / m04['patch']],
                    stack_root / ('m04-patch-check.log' if step else 'm04-patch-apply.log'),
                )
            for entry in m04['files']:
                require(
                    digest(source_root / entry['path'], normalized=True) == entry['afterSha256'],
                    f"M0.4 patched source hash mismatch: {stack_name}/{entry['path']}",
                )
            if 'online' in stack_lock:
                online_layer = stack_lock['online']
                for step in ('--check', None):
                    execute(
                        ['git', '-c', 'core.autocrlf=false', '-C', source_root, 'apply',
                         *([step] if step else []), PACKAGE / online_layer['patch']],
                        stack_root / ('online-patch-check.log' if step else 'online-patch-apply.log'),
                    )
                for entry in online_layer['files']:
                    require(
                        digest(source_root / entry['path'], normalized=True) == entry['afterSha256'],
                        f"Venom Online patched source hash mismatch: {stack_name}/{entry['path']}",
                    )
                # The runtime's kernel CMakeLists reads the libraries from <source>/venom-online.
                staged = 0
                for rel, expected in online_lock['files'].items():
                    if rel.startswith('libsodium-'):
                        continue
                    target = source_root / 'venom-online' / rel
                    durable(target, (online_root / rel).read_bytes())
                    require(digest(target) == expected, f'Staged online source mismatch: {rel}')
                    staged += 1
                print(f'{stack_name}: Venom Online layer applied, {staged} library files staged', flush=True)
        if stack_name == 'gpu':
            overlays = stack_root / 'overlays'
            for name, expected in stack_lock['overlayFiles'].items():
                target = overlays / name
                durable(target, (PACKAGE / stack_name / name).read_bytes())
                require(digest(target) == expected, f'Copied overlay hash mismatch: {name}')
            cmake_file = source_root / 'src/graphics/CMakeLists.txt'
            durable(
                cmake_file,
                cmake_file.read_bytes() + ('\ninclude("' + (overlays / 'venom-gpu-overlays.cmake').as_posix() + '")\n').encode(
                ),
            )
        source_directories[stack_name] = str(source_root)
        print(f'{stack_name}: pinned source and patch stage passed', flush=True)
    receipt = {
        'origin': lock['origin'],
        'revision': lock['revision'],
        'submodules': lock['submodules'],
        'patchLockSha256': digest(lock_path),
        'sourceOnly': True,
        'networkUsed': False,
        'sources': source_directories,
        'compilers': versions,
        'deterministic': bool(arguments.deterministic),
        'toolchainIdentity': toolchain['identity'] if toolchain else None,
        'venomOnline': bool(arguments.deterministic and 'online' in lock['stacks']['runtime']),
        'onlineSourceLockSha256': lock.get('onlineSourceLockSha256') if arguments.deterministic else None,
        'stagePassed': ['runtime', 'gpu'],
        'buildPassed': [],
        'runtimeTested': False,
        'gameLaunched': False,
    }
    save(arguments.output / 'sdk-stage-receipt.json', receipt)
    if arguments.stage_only:
        return
    cmake = shutil.which(arguments.cmake)
    ninja = shutil.which(arguments.ninja)
    require(cmake and ninja, 'CMake and Ninja must be installed and resolvable')
    if arguments.deterministic and 'online' in lock['stacks']['runtime']:
        # v0.1.12-online-test: the pinned libsodium.lib (the kernel CMakeLists checks the pin again).
        sys.path.insert(0, str(PACKAGE))
        import venom_libsodium  # sibling module: native/sdk/venom_libsodium.py

        sodium_lib = venom_libsodium.build(online_root / 'libsodium-1.0.22',
                                           arguments.output / 'runtime' / 'libsodium',
                                           arguments.clang23.parent, arguments.jobs)
        require(digest(sodium_lib) == online_lock['libsodiumLibSha256'], 'libsodium.lib differs from the pin')
        receipt['libsodiumSha256'] = digest(sodium_lib)
        save(arguments.output / 'sdk-stage-receipt.json', receipt)
    for stack_name in ('runtime', 'gpu'):
        stack_root = arguments.output / stack_name
        compiler = arguments.clang23 if stack_name == 'runtime' else arguments.clang22
        configure = [
            cmake,
            '-S',
            stack_root / 'source',
            '-B',
            stack_root / 'build',
            '-G',
            'Ninja',
            '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
            f'-DCMAKE_CXX_COMPILER={compiler.as_posix()}',
            f"-DCMAKE_C_COMPILER={compiler.with_name('clang.exe').as_posix()}",
            f'-DCMAKE_MAKE_PROGRAM={Path(ninja).as_posix()}',
            '-DCMAKE_CXX_FLAGS=-mssse3',
            '-DREXGLUE_USE_D3D12=ON',
            '-DREXGLUE_USE_VULKAN=OFF',
            '-DREXGLUE_BUILD_TESTS=OFF',
            '-DREXGLUE_ENABLE_FIDELITYFX=OFF',
            '-DREXGLUE_ENABLE_TRACY=ON',
            '-DREXGLUE_ENABLE_PERF_COUNTERS=ON',
        ]
        if arguments.deterministic:
            pin = ' '.join(f'"{flag}"' if ' ' in flag else flag for flag in toolchain['pinFlags'])
            configure = [c for c in configure if not str(c).startswith('-DCMAKE_CXX_FLAGS=')]
            configure += [
                f'-DCMAKE_CXX_FLAGS=-mssse3 {pin}',
                f'-DCMAKE_C_FLAGS={pin}',
                '-DVENOM_DETERMINISTIC_PROFILE=ON',
            ]
            # Path-independent objects and PDBs: relative paths, per-object S_OBJNAME and a
            # fixed /pdbsourcepath (native/sdk/venom_repro_launcher.py).
            launcher = ';'.join([Path(sys.executable).as_posix(), '-B',
                                 (PACKAGE / 'venom_repro_launcher.py').as_posix(),
                                 stack_root.as_posix()])
            for lang in ('C', 'CXX'):
                configure += [f'-DCMAKE_{lang}_COMPILER_LAUNCHER={launcher}',
                              f'-DCMAKE_{lang}_LINKER_LAUNCHER={launcher}']
        execute(configure, stack_root / 'configure.log')
        print(f'{stack_name}: configure passed', flush=True)
        if arguments.configure_only:
            continue
        targets = ['rexruntime', 'rexglue'] if stack_name == 'runtime' else ['rexgpu-xenos']
        execute(
            [
                cmake,
                '--build',
                stack_root / 'build',
                '--parallel',
                str(arguments.jobs),
                '--target',
                *targets,
            ],
            stack_root / 'build.log',
        )
        receipt['buildPassed'].append(stack_name)
        save(arguments.output / 'sdk-build-progress.json', receipt)
    if arguments.configure_only:
        save(arguments.output / 'sdk-configure-receipt.json', receipt)
        return
    runtime_artifacts = arguments.output / 'runtime/source/out/win-amd64'
    gpu_artifacts = arguments.output / 'gpu/source/out/win-amd64'
    runtime_bundle = arguments.output / 'sdk-bundle'
    runtime_bundle.mkdir()
    dll_hashes = {}
    for name, root in (
        ('rexruntimerd.dll', runtime_artifacts),
        ('TracyClientrd.dll', runtime_artifacts),
        ('rexgpu-xenosrd.dll', gpu_artifacts),
    ):
        durable(runtime_bundle / name, (root / name).read_bytes())
        dll_hashes[name] = digest(runtime_bundle / name)
    receipt.update(
        {
            'cli': str(runtime_artifacts / 'rexgluerd.exe'),
            'cliSha256': digest(runtime_artifacts / 'rexgluerd.exe'),
            'dllSha256': dll_hashes,
            'runtimeBundle': str(runtime_bundle),
            'sdkSource': source_directories['runtime'],
            'sdkBuild': str(arguments.output / 'runtime/build'),
            'sdkLibs': str(runtime_artifacts),
            'qualificationRequired': [
                'owned-input codegen comparison',
                'title link and static ABI',
                'separate runtime acceptance',
            ],
        },
    )
    save(arguments.output / 'sdk-build-receipt.json', receipt)
    print(f"SDK source build complete: {arguments.output / 'sdk-build-receipt.json'}", flush=True)


if __name__ == '__main__':
    main()

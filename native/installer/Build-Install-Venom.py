"""Build the pinned Venom SDK, helper and exact TU2 title, then install without launching.

A release package holds the engine, the content tool and everything of the game executable that does not
come from the game (native/prebuilt); then only the player's own game files are translated and compiled
here. Passing --sdk-checkout builds everything from source instead (release PC and developers)."""

import argparse
from hashlib import file_digest, sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import datetime

sys.path.insert(0, str(Path(__file__).resolve().parent))  # embeddable Python: no script dir
from save_upgrade import prepare_saves, present_dlc
import venom_prebuilt


def auto_jobs():
    """v0.1.17: compile in parallel on most of the PC: one job per CPU thread, at most one per
    2 GB of memory (a large title unit needs about 1.5 GB), never fewer than 2."""
    threads = os.cpu_count() or 2
    try:
        import ctypes

        class MemoryStatus(ctypes.Structure):
            _fields_ = [('dwLength', ctypes.c_ulong), ('dwMemoryLoad', ctypes.c_ulong),
                        ('ullTotalPhys', ctypes.c_ulonglong), ('ullAvailPhys', ctypes.c_ulonglong),
                        ('ullTotalPageFile', ctypes.c_ulonglong), ('ullAvailPageFile', ctypes.c_ulonglong),
                        ('ullTotalVirtual', ctypes.c_ulonglong), ('ullAvailVirtual', ctypes.c_ulonglong),
                        ('ullAvailExtendedVirtual', ctypes.c_ulonglong)]
        status = MemoryStatus()
        status.dwLength = ctypes.sizeof(MemoryStatus)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
            threads = min(threads, int(status.ullTotalPhys // (2 * 1024 ** 3)))
    except (AttributeError, OSError):
        pass
    return max(2, min(threads, 32))


PACKAGE = Path(__file__).resolve().parent
NATIVE = PACKAGE.parent
TITLE = 'venom_fnc_tu2_dlc.exe'
RUNTIME = ('rexruntimerd.dll', 'rexgpu-xenosrd.dll', 'TracyClientrd.dll')
APT_FILES = ('aptpatch_display.py', 'ebbig.py', 'refpack_enc.py', 'refpack.py')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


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


def load(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def expect_codegen(path, expected_sha256, online):
    """Venom M0.4: online builds compare the generator output by its normalized identity
    (native/title/venom_m04_codegen.py): the qualified material modulo the M0.4 FP forms."""
    if not online:
        return expect(path, expected_sha256)
    sys.path.insert(0, str(NATIVE / 'title'))
    from venom_m04_codegen import normalized_sha256
    actual = normalized_sha256(path.read_bytes())
    require(actual == expected_sha256.lower(), f'M0.4 normalized hash mismatch: {path}: {actual}')
    return actual


def qualify_codegen(generated, expected_sources, online):
    """Qualify the generator output against the 431 pinned materials.

    Offline (v0.1.10 behaviour): every material must match its pinned hash.
    Online (Venom M0.4): the generator emits the deterministic FP forms, which are longer, and
    TU partitioning is by emitted size, so a function can move between recomp TUs (observed:
    delegate_82DAFF58, recomp.193 -> recomp.179). Every non-recomp material must match by its
    normalised hash (venom_m04_codegen.normalize). The 212 recomp TUs must all exist and
    together contain exactly the qualified multiset of normalised function definitions
    (native/title/codegen-function-set.json). codegen.partition.json records the partition
    itself and is excluded from the per-file check for the same reason.
    """
    if not online:
        for name, expected_hash in expected_sources.items():
            expect(generated / name, expected_hash)
        return
    sys.path.insert(0, str(NATIVE / 'title'))
    from venom_m04_codegen import RECOMP_RE, function_set, normalized_sha256
    recomp = []
    for name, expected_hash in expected_sources.items():
        path = generated / name
        require(path.is_file(), f'Missing generator material: {path}')
        if RECOMP_RE.match(name):
            recomp.append(path.read_bytes())
            continue
        if name == 'codegen.partition.json':
            continue
        actual = normalized_sha256(path.read_bytes())
        require(actual == expected_hash.lower(), f'M0.4 normalized hash mismatch: {path}: {actual}')
    record = load(NATIVE / 'title/codegen-function-set.json')
    require(len(recomp) == record['recompTranslationUnits'], 'Recomp TU count differs')
    actual = function_set(recomp)
    require(
        actual['functions'] == record['functions'] and actual['sha256'] == record['functionSetSha256'],
        f"M0.4 recomp function set differs: {actual}",
    )


def expect(path, expected_sha256):
    require(
        bool(re.fullmatch('[a-fA-F0-9]{64}', expected_sha256 or '')),
        f'Invalid expected hash: {path}',
    )
    actual_sha256 = digest(path)
    require(actual_sha256 == expected_sha256.lower(), f'Hash mismatch: {path}: {actual_sha256}')
    return actual_sha256


def inspect_abi(readobj, artifact_paths, logs_root):
    exports = {}
    imports = {}
    artifact_records = {}
    for path in artifact_paths:
        inspection_output = subprocess.check_output(
            [str(readobj), '--file-headers', '--coff-imports', '--coff-exports', str(path)],
        )
        durable(logs_root / f'{path.name}.abi.txt', inspection_output)
        inspection_text = inspection_output.decode('utf-8')
        require('IMAGE_FILE_MACHINE_AMD64' in inspection_text, f'Expected AMD64: {path}')
        exports[path.name.lower()] = {
            match.group(1)
            for match in re.finditer('Export \\{\\s*Ordinal: \\d+\\s*Name: ([^\\n]+)', inspection_text)
        }
        imports[path.name.lower()] = {}
        for block in re.findall('Import \\{(.*?)\\n\\}', inspection_text, re.S):
            name = re.search('\\n  Name: ([^\\n]+)', block).group(1).lower()
            imports[path.name.lower()][name] = re.findall('\\n  Symbol: (.*?) \\(\\d+\\)', block)
        artifact_records[path.name] = {
            'sha256': digest(path),
            'length': path.stat().st_size,
            'abiLogSha256': sha256(inspection_output).hexdigest(),
        }
    resolved = []
    for consumer, modules in imports.items():
        for provider, imported_symbols in modules.items():
            if provider not in exports:
                continue
            missing_symbols = sorted(set(imported_symbols) - exports[provider])
            require(
                not missing_symbols,
                f'Unresolved imports: {consumer}->{provider}:{missing_symbols}',
            )
            resolved.append(
                {
                    'consumer': consumer,
                    'provider': provider,
                    'count': len(imported_symbols),
                    'unresolved': [],
                },
            )
    return {
        'files': artifact_records,
        'privateImports': resolved,
        'imports': imports,
        'exportCounts': {k: len(v) for k, v in exports.items()},
    }


def verify_runtime_imports(abi, expected_by_consumer, consumer):
    provider = 'rexruntimerd.dll'
    actual = abi['imports'].get(consumer, {}).get(provider, [])
    expected = expected_by_consumer[consumer]
    actual_set, expected_set = set(actual), set(expected)
    require(
        bool(expected) and len(expected_set) == len(expected),
        f'Invalid pinned runtime import list for {consumer}',
    )
    require(
        actual_set == expected_set and len(actual) == len(expected),
        f'Runtime imports differ for {consumer}: '
        f'missing={sorted(expected_set - actual_set)}, '
        f'unexpected={sorted(actual_set - expected_set)}, '
        f'expected count={len(expected)}, actual count={len(actual)}',
    )


def failure_tail(log_path):
    """The last lines of a failed step's log, so the setup window shows the reason."""
    lines = log_path.read_text(encoding='utf-8', errors='replace').strip().splitlines()[-12:]
    return '\n' + '\n'.join('  ' + line[:400] for line in lines) if lines else ''


def write_play_command(output_root, powershell, launcher):
    """v0.1.28: 'Play Venom.cmd', so the game starts with a double-click also when PowerShell 7 is only in
    Venom's own folder. A player's own file with that name is left alone."""
    target = output_root / 'Play Venom.cmd'
    mark = 'rem Made by Venom setup.'
    if target.is_file() and mark not in target.read_text(encoding='utf-8', errors='replace'):
        return
    command = [str(path).replace('%', '%%') for path in (powershell, launcher)]
    target.write_bytes('\r\n'.join((
        '@echo off', mark, 'chcp 65001 >nul',
        f'"{command[0]}" -NoProfile -ExecutionPolicy Bypass -File "{command[1]}" %*',
        'if errorlevel 1 pause', '')).encode('utf-8'))


def release_version():
    """v0.1.9: release tag of this package (release ZIP manifest, else venom-release.json)."""
    for path, key in ((NATIVE.parent / 'PACKAGE-MANIFEST.json', 'releaseVersion'),
                      (PACKAGE / 'venom-release.json', 'version')):
        if path.is_file():
            value = load(path).get(key)
            if isinstance(value, str) and re.fullmatch(r'v\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?', value):
                return value
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name, helptext in [
        (
            'sdk-checkout',
            'Local pinned SDK checkout with its populated submodule Git objects; read only.',
        ),
        (
            'game-data-root',
            'Caller-owned extracted game root containing the exact retail default.xex.',
        ),
        ('update-data-root', 'Caller-owned verified TU2 root containing default.xexp.'),
        (
            'dlc-title-root',
            'Caller-owned title 45410915 directory containing 00000002 and Headers.',
        ),
        ('apt-tools-root', 'Caller-provided aptpatch_display.py,refpack_enc.py,andrefpack.py.'),
        (
            'output',
            'Fresh private build/install output; all generated code and binaries remain here.',
        ),
        ('clang23', 'LLVM 23.1.4 clang++.exe.'),
        ('clang22', 'LLVM 22.1.8 clang++.exe.'),
    ]:
        if name == 'apt-tools-root':
            parser.add_argument(
                '--' + name,
                type=Path,
                default=PACKAGE / 'apt-tools',
                help='Optional locked APT source directory (default: bundled apt-tools).',
            )
        else:
            optional = name in ('sdk-checkout', 'clang23', 'clang22')
            parser.add_argument('--' + name, type=Path, required=not optional,
                                help=helptext + (' Source builds only.' if optional else ''))
    parser.add_argument(
        '--install-root',
        type=Path,
        help='Fresh installation directory inside output (default:output/installed).',
    )
    parser.add_argument(
        '--previous-output',
        type=Path,
        help='Optional earlier Venom output folder. A single existing install beside the new output is detected automatically.',
    )
    parser.add_argument(
        '--update-in-place',
        action='store_true',
        help=('v0.1.9: rebuild/reinstall inside an existing Venom output. venom_maintenance.py moves '
              'stale stages, the launcher and the old receipts into venom-backups first; user-data '
              'and runs stay where they are.'),
    )
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--powershell', default='pwsh')
    parser.add_argument('--jobs', type=int, default=None,
                        help='Parallel compile jobs (default: automatic, from CPU threads and memory).')
    parser.add_argument(
        '--reuse-title-from',
        type=Path,
        help=('v0.1.17: the earlier title folder of this install (moved aside by venom_maintenance.py). '
              'Unchanged title objects are copied from it instead of recompiled.'),
    )
    parser.add_argument(
        '--online',
        action='store_true',
        help=('Venom Online M0.4: build with the deterministic profile required for online '
              'fights. Refuses any toolchain other than native/sdk/venom-toolchain-lock.json '
              '(LLVM 23.1.4/22.1.8, MSVC STL and Windows SDK), applies the M0.4 SDK patch layer '
              'and qualifies the M0.4 generator output by its normalized identity.'),
    )
    parser.add_argument(
        '--resume',
        action='store_true',
        help=('Reuse completed, hash-verified stages; equivalent APT sources and a fresh '
         'install child may be rebound.'),
    )
    arguments = parser.parse_args()
    if arguments.jobs is None:
        arguments.jobs = auto_jobs()
    require(arguments.jobs > 0, '--jobs must be positive')
    for name, value in vars(arguments).items():
        if isinstance(value, Path) and name != 'previous_output':
            setattr(arguments, name, value.resolve())
    prebuilt = None
    if arguments.sdk_checkout is None:
        prebuilt = venom_prebuilt.folder(NATIVE)
        require(prebuilt is not None, 'This is the source-only package. Download the Windows installer ZIP, or '
                                      'pass --sdk-checkout, --clang23 and --clang22 to build from source')
        arguments.online = True
        print('Checking the ready-made Venom files...', flush=True)
        prebuilt_record = venom_prebuilt.verify(prebuilt)
    else:
        require(arguments.clang23 and arguments.clang22, 'A source build needs --clang23 and --clang22')
    output_root = arguments.output
    arguments.install_root = arguments.install_root or output_root / 'installed'
    require(
        arguments.install_root.is_relative_to(output_root),
        'Install root must stay within the private output',
    )
    for owned in (
        arguments.game_data_root,
        arguments.update_data_root,
        arguments.dlc_title_root,
        arguments.sdk_checkout,
        arguments.apt_tools_root,
    ):
        if owned is None:
            continue
        require(
            not output_root.is_relative_to(owned) and (not owned.is_relative_to(output_root)),
            f'Output overlaps read-only input:{owned}',
        )
    require(
        arguments.game_data_root != arguments.update_data_root,
        'Game and update roots must be distinct',
    )
    for ancestor in (output_root, *output_root.parents):
        if ancestor.exists():
            require(
                not getattr(ancestor.lstat(), 'st_file_attributes', 0) & 1024,
                f'Output path redirection:{ancestor}',
            )
    base_profile_path = NATIVE / 'title/title-build-profile.json'
    base_title_profile = load(base_profile_path)
    sdk_source_lock_path = NATIVE / 'sdk/sdk-source-lock.json'
    runtime_import_lock_path = PACKAGE / 'runtime-import-lock.json'
    runtime_import_lock = load(runtime_import_lock_path)
    require(runtime_import_lock['format'] == 1, 'Unexpected ABI lock format')
    require(
        runtime_import_lock['sdkSourceLockSha256'] == digest(sdk_source_lock_path),
        'Runtime import lock does not match the SDK source lock',
    )
    expected_runtime_imports = runtime_import_lock['rexruntimerd.dll']
    retail_xex = arguments.game_data_root / 'default.xex'
    tu2_patch = arguments.update_data_root / 'default.xexp'
    expect(retail_xex, base_title_profile['inputHashes']['retailXex'])
    expect(tu2_patch, base_title_profile['inputHashes']['tu2Xexp'])
    apt_lock_path = PACKAGE / 'apt-tools/source-lock.json'
    apt_lock = load(apt_lock_path)
    require(
        set(apt_lock['BundledSha256']) == set(APT_FILES),
        'APT source lock must bind all four helpers',
    )
    for name, expected_hash in apt_lock['BundledSha256'].items():
        expect(PACKAGE / 'apt-tools' / name, expected_hash)
        expect(arguments.apt_tools_root / name, expected_hash)
    # v0.1.7: the SBS settings overlay builder also needs the bundled Apt disassembler.
    for name, expected_hash in apt_lock['AdditionalSha256'].items():
        expect(PACKAGE / 'apt-tools' / name, expected_hash)
    dlc_manifest = load(PACKAGE / 'owned-dlc-manifest.json')
    dlc_manifest = present_dlc(arguments.dlc_title_root, dlc_manifest)
    for entry in dlc_manifest:
        rel = Path(entry['Path'])
        require(not rel.is_absolute() and '..' not in rel.parts, f'Invalid DLC manifest path: {rel}')
        expect(arguments.dlc_title_root / rel, entry['SHA256'])
    input_identity = {
        'args': {
            k: str(v) if isinstance(v, Path) else v
            for (k, v) in vars(arguments).items()
            if v is not None or k not in ('sdk_checkout', 'clang23', 'clang22')
            if k not in ('resume', 'previous_output', 'update_in_place', 'reuse_title_from', 'jobs')
        },
        'retailSha256': digest(retail_xex),
        'tu2Sha256': digest(tu2_patch),
        'sdkLockSha256': digest(sdk_source_lock_path),
        'runtimeImportLockSha256': digest(runtime_import_lock_path),
        'immutableTitleProfileSha256': digest(base_profile_path),
        'dlcManifestSha256': digest(PACKAGE / 'owned-dlc-manifest.json'),
        'aptToolsSha256': {
            runtime_filename: digest(arguments.apt_tools_root / runtime_filename)
            for runtime_filename in ('aptpatch_display.py', 'refpack_enc.py', 'refpack.py')
        },
    }
    if prebuilt:
        input_identity['prebuiltSha256'] = venom_prebuilt.identity(NATIVE)
    in_place = arguments.update_in_place and output_root.is_dir() and not (output_root / 'pipeline-inputs.json').exists()
    if in_place:
        require(not arguments.resume, '--update-in-place and --resume are separate modes')
        require(arguments.previous_output is None, '--update-in-place keeps the saves already in the output')
        require(not arguments.install_root.exists(), 'Move the old launcher folder aside before an in-place update')
        save(output_root / 'pipeline-inputs.json', input_identity)
    elif output_root.exists():
        require(
            arguments.resume,
            ('Existing output refused; choose a fresh output or explicitly resume '
             'completed stages'),
        )
        previous_input_identity = load(output_root / 'pipeline-inputs.json')
        comparison_identity = json.loads(json.dumps(previous_input_identity))
        # v0.1.17: the job count is not a build input (older outputs recorded it).
        comparison_identity['args'].pop('jobs', None)
        input_changes = []
        for argument_name in ('apt_tools_root', 'install_root'):
            if comparison_identity['args'][argument_name] != input_identity['args'][argument_name]:
                input_changes.append(
                    {
                        'field': 'args.' + argument_name,
                        'before': comparison_identity['args'][argument_name],
                        'after': input_identity['args'][argument_name],
                    },
                )
                comparison_identity['args'][argument_name] = input_identity['args'][argument_name]
        require(
            comparison_identity == input_identity,
            'Resume compile/media inputs differ from the original invocation',
        )
        if input_changes:
            if any((change['field'] == 'args.install_root' for change in input_changes)):
                require(
                    not arguments.install_root.exists(),
                    'A rebound install destination must be fresh',
                )
            before_sha = digest(output_root / 'pipeline-inputs.json')
            durable(
                output_root / f'pipeline-inputs-before-{before_sha[:12]}.json',
                (output_root / 'pipeline-inputs.json').read_bytes(),
            )
            if (output_root / 'build-install-receipt.json').exists():
                prior_receipt_sha = digest(output_root / 'build-install-receipt.json')
                durable(
                    output_root / f'build-install-receipt-before-{prior_receipt_sha[:12]}.json',
                    (output_root / 'build-install-receipt.json').read_bytes(),
                )
            save(
                output_root / f'input-rebinding-{before_sha[:12]}.json',
                {
                    'changes': input_changes,
                    'preservedInputsSha256': before_sha,
                    'unchangedCompileAndMediaIdentity': True,
                    'aptSourceLockSha256': digest(apt_lock_path),
                    'allFourNewAptSourcesMatchLock': True,
                },
            )
            save(output_root / 'pipeline-inputs.json', input_identity)
    else:
        require(not arguments.resume, 'Cannot resume a missing output')
        output_root.mkdir(parents=True)
        save(output_root / 'pipeline-inputs.json', input_identity)
    temp_root = output_root / 'temp'
    temp_root.mkdir(exist_ok=True)
    logs_root = output_root / 'logs'
    logs_root.mkdir(exist_ok=True)
    child_environment = dict(os.environ, TEMP=str(temp_root), TMP=str(temp_root))
    staged_apt = output_root / 'apt-tools'
    staged_apt.mkdir(exist_ok=True)
    for name in (*APT_FILES, *apt_lock['AdditionalSha256'], 'LICENSE', 'NOTICE', 'source-lock.json', 'README.txt'):
        source_path = arguments.apt_tools_root / name if name in APT_FILES else PACKAGE / 'apt-tools' / name
        target_path = staged_apt / name
        if target_path.exists():
            expect(target_path, digest(source_path))
        else:
            durable(target_path, source_path.read_bytes())
    save(
        output_root / 'apt-tools-validation.json',
        {
            'sourceRoot': str(arguments.apt_tools_root),
            'installedToolRoot': str(staged_apt),
            'sourceLockSha256': digest(apt_lock_path),
            'helperSha256': {name: digest(staged_apt / name) for name in APT_FILES},
            'allFourSourcesMatchLock': True,
        },
    )
    current_phases = ['stage-apt-tools']
    commands = load(output_root / 'commands.json') if (output_root / 'commands.json').exists() else []

    def execute(phase_name, command, working_directory=None):
        print(f'{phase_name}: starting', flush=True)
        current_phases.append(phase_name)
        log_path = logs_root / (phase_name + '.log')
        commands.append(
            {
                'phase': phase_name,
                'argv': [str(argument) for argument in command],
                'cwd': str(working_directory) if working_directory else None,
                'log': str(log_path),
            },
        )
        save(output_root / 'commands.json', commands)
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
            (
                f'{phase_name} failed (code {completed_process.returncode}). Log: {log_path}'
                + failure_tail(log_path)
            ),
        )
        print(f'{phase_name}: passed', flush=True)
    if not prebuilt:
        readobj = arguments.clang23.with_name('llvm-readobj.exe')
        require(readobj.is_file(), f'Missing LLVM object inspector: {readobj}')
    sdk_output_root = output_root / 'sdk'
    sdk_receipt_path = sdk_output_root / 'sdk-build-receipt.json'
    if not sdk_receipt_path.exists():
        require(
            not sdk_output_root.exists(),
            'Incomplete SDK stage retained; it has no completed receipt',
        )
        if prebuilt:
            venom_prebuilt.stage_engine(prebuilt, output_root)
            print('engine: ready', flush=True)
        else:
            execute(
                'sdk-build',
                [
                    sys.executable,
                    '-B',
                    NATIVE / 'sdk/build-sdk.py',
                    '--upstream',
                    arguments.sdk_checkout,
                    '--output',
                    sdk_output_root,
                    '--clang23',
                    arguments.clang23,
                    '--clang22',
                    arguments.clang22,
                    '--cmake',
                    arguments.cmake,
                    '--ninja',
                    arguments.ninja,
                    '--jobs',
                    str(arguments.jobs),
                    *(['--deterministic'] if arguments.online else []),
                ],
            )
    sdk_build_record = load(sdk_receipt_path)
    require(
        bool(sdk_build_record.get('deterministic')) == bool(arguments.online),
        'SDK stage determinism does not match --online; use a fresh output',
    )
    require(sdk_build_record['buildPassed'] == ['runtime', 'gpu'], 'Both SDK source builds required')
    require(
        sdk_build_record['patchLockSha256'] == digest(sdk_source_lock_path),
        'SDK patch lock differs',
    )
    runtime_bundle = Path(sdk_build_record['runtimeBundle'])
    if not prebuilt:
        sdk_source_root = Path(sdk_build_record['sdkSource'])
        sdk_build_root = Path(sdk_build_record['sdkBuild'])
        sdk_libraries_root = Path(sdk_build_record['sdkLibs'])
    sdk_cli = Path(sdk_build_record['cli'])
    expect(sdk_cli, sdk_build_record['cliSha256'])
    for name, expected_hash in sdk_build_record['dllSha256'].items():
        expect(runtime_bundle / name, expected_hash)
    # The ready-made files are hash-checked copies of the ones inspected on the release PC.
    sdk_abi = prebuilt_record['abi']['sdk'] if prebuilt else inspect_abi(
        readobj,
        [sdk_cli, *[runtime_bundle / runtime_filename for runtime_filename in RUNTIME]],
        logs_root / 'sdk-abi',
    )
    verify_runtime_imports(sdk_abi, expected_runtime_imports, 'rexgluerd.exe')
    verify_runtime_imports(sdk_abi, expected_runtime_imports, 'rexgpu-xenosrd.dll')
    save(output_root / 'sdk-abi-receipt.json', sdk_abi)
    qualification = output_root / 'codegen-qualification'
    q_receipt = qualification / 'codegen-qualification-receipt.json'
    expected_sources = load(NATIVE / 'title/codegen-source-hashes.json')
    if not q_receipt.exists():
        require(not qualification.exists(), 'Incomplete codegen qualification retained without receipt')
        generated = qualification / 'generated/default'
        generated.mkdir(parents=True)
        assets = qualification / 'assets'
        assets.mkdir()
        durable(assets / 'default.xex', retail_xex.read_bytes())
        durable(assets / 'default.xexp', tu2_patch.read_bytes())
        manifest = NATIVE / 'title/venom_fnc_canonical_tu2_manifest.toml'
        durable(qualification / manifest.name, manifest.read_bytes())
        durable(
            generated / 'codegen.partition.json',
            (NATIVE / 'title/codegen.partition.json').read_bytes(),
        )
        execute('sdk-owned-codegen', [sdk_cli, 'codegen', manifest.name, "--ignore-stamp"], qualification)
        qualify_codegen(generated, expected_sources, arguments.online)
        require(len(expected_sources) == 431, 'Expected 431 qualified codegen materials')
        save(
            q_receipt,
            {
                'cliSha256': digest(sdk_cli),
                'retailSha256': digest(retail_xex),
                'tu2Sha256': digest(tu2_patch),
                'expectedSourceHashesSha256': digest(NATIVE / 'title/codegen-source-hashes.json'),
                'materialsMatched': 431,
                'runtimeTested': False,
            },
        )
    qualification_record = load(q_receipt)
    require(
        (
            qualification_record['cliSha256'] == digest(sdk_cli)
            and qualification_record['materialsMatched'] == 431
        ),
        'Stale SDK codegen qualification',
    )
    qualify_codegen(qualification / 'generated/default', expected_sources, arguments.online)
    content_tool_output_root = output_root / 'content-tool'
    helper_receipt_path = content_tool_output_root / 'content-tool-receipt.json'
    if not helper_receipt_path.exists():
        require(
            not content_tool_output_root.exists(),
            'Incomplete content-helper stage retained without receipt',
        )
        if prebuilt:
            venom_prebuilt.stage_content_tool(prebuilt, output_root)
            print('content-tool: ready', flush=True)
        else:
            execute(
                'content-helper-build',
                [
                    sys.executable,
                    '-B',
                    NATIVE / 'content-tool/build-content-tool.py',
                    '--sdk-receipt',
                    sdk_receipt_path,
                    '--clang23',
                    arguments.clang23,
                    '--output',
                    content_tool_output_root,
                ],
            )
    content_tool_record = load(helper_receipt_path)
    content_tool_bin_root = Path(content_tool_record['ToolRoot'])
    require(
        content_tool_record['SdkBuildReceiptSha256'] == digest(sdk_receipt_path),
        'Content helper SDK binding differs',
    )
    for name, expected_hash in content_tool_record['ToolFiles'].items():
        expect(content_tool_bin_root / name, expected_hash)
    helper_abi = prebuilt_record['abi']['contentTool'] if prebuilt else inspect_abi(
        readobj,
        [
            content_tool_bin_root / runtime_filename
            for runtime_filename in content_tool_record['ToolFiles']
        ],
        logs_root / 'content-helper-abi',
    )
    save(output_root / 'content-helper-abi-receipt.json', helper_abi)
    # Bind fresh SDK hashes only after static ABI and owned-codegen qualification.
    # The public title profile remains immutable; this recipe is private output.
    bound_title_recipe = output_root / 'bound-title-recipe'
    binding_path = bound_title_recipe / 'recipe-binding-receipt.json'
    if prebuilt and not binding_path.exists():
        require(not bound_title_recipe.exists(), 'Incomplete bound title recipe retained without receipt')
        bound_title_recipe.mkdir()
        for name in ('title-build-profile.json', 'author-hook-transforms.json'):
            durable(bound_title_recipe / name, (NATIVE / 'title' / name).read_bytes())
        save(
            binding_path,
            {
                'baseProfileSha256': digest(base_profile_path),
                'boundProfileSha256': digest(bound_title_recipe / 'title-build-profile.json'),
                'sdkBuildReceiptSha256': digest(sdk_receipt_path),
                'prebuiltSha256': input_identity['prebuiltSha256'],
                'bindingChanges': [],
            },
        )
    if not binding_path.exists():
        require(
            not bound_title_recipe.exists(),
            'Incomplete bound title recipe retained without receipt',
        )
        bound_title_recipe.mkdir()
        for source_path in (NATIVE / 'title').rglob('*'):
            if source_path.is_file():
                durable(
                    bound_title_recipe / source_path.relative_to(NATIVE / 'title'),
                    source_path.read_bytes(),
                )
        bound_title_profile = load(base_profile_path)
        bound_title_profile['inputHashes']['rexglue'] = digest(sdk_cli)
        bound_title_profile['runtimeFiles'] = sdk_build_record['dllSha256']
        for name in bound_title_profile['sdkLibraries']:
            bound_title_profile['sdkLibraries'][name] = digest(sdk_libraries_root / name)
        for name in ('objects', 'compileProfiles', 'compilerVersions', 'linkFlags', 'linkLibraries'):
            require(
                bound_title_profile[name] == base_title_profile[name],
                f'Illegal profile binding change: {name}',
            )
        save(bound_title_recipe / 'title-build-profile.json', bound_title_profile)
        if arguments.online:
            for name in ('venom_toolchain.py', 'venom-toolchain-lock.json', 'venom-toolchain-files.json'):
                durable(bound_title_recipe / name, (NATIVE / 'sdk' / name).read_bytes())
        save(
            binding_path,
            {
                'baseProfileSha256': digest(base_profile_path),
                'boundProfileSha256': digest(bound_title_recipe / 'title-build-profile.json'),
                'sdkBuildReceiptSha256': digest(sdk_receipt_path),
                'sdkAbiReceiptSha256': digest(output_root / 'sdk-abi-receipt.json'),
                'codegenQualificationReceiptSha256': digest(q_receipt),
                'contentHelperAbiReceiptSha256': digest(output_root / 'content-helper-abi-receipt.json'),
                'bindingChanges': ['inputHashes.rexglue', 'runtimeFiles', 'sdkLibraries'],
            },
        )
    binding_record = load(binding_path)
    expect(bound_title_recipe / 'title-build-profile.json', binding_record['boundProfileSha256'])
    require(
        binding_record['sdkBuildReceiptSha256'] == digest(sdk_receipt_path),
        'Stale title SDK binding',
    )
    require(
        digest(base_profile_path) == input_identity['immutableTitleProfileSha256'],
        'Public base profile changed',
    )
    title_output_root = output_root / 'title'
    title_receipt_path = title_output_root / 'build-receipt.json'
    if not title_receipt_path.exists():
        require(not title_output_root.exists(), 'Incomplete title build retained without receipt')
        if prebuilt:
            execute(
                'title-build',
                [
                    sys.executable, '-B', NATIVE / 'title/venom_guest_build.py',
                    '--prebuilt', prebuilt,
                    '--generated', qualification / 'generated/default',
                    '--output', title_output_root,
                    '--jobs', str(arguments.jobs),
                ],
            )
        else:
            execute(
                'title-build',
                [
                    sys.executable,
                    '-B',
                    bound_title_recipe / 'build-venom-tu2.py',
                    '--retail-xex',
                    retail_xex,
                    '--tu2-xexp',
                    tu2_patch,
                    '--rexglue',
                    sdk_cli,
                    '--sdk-source',
                    sdk_source_root,
                    '--sdk-build',
                    sdk_build_root,
                    '--sdk-libs',
                    sdk_libraries_root,
                    '--runtime',
                    runtime_bundle,
                    '--clang23',
                    arguments.clang23,
                    '--clang22',
                    arguments.clang22,
                    '--output',
                    title_output_root,
                    '--jobs',
                    str(arguments.jobs),
                    *(['--deterministic'] if arguments.online else []),
                    *(['--reuse-from', arguments.reuse_title_from]
                      if arguments.reuse_title_from and (arguments.reuse_title_from / 'build-receipt.json').is_file()
                      else []),
                ],
            )
    title_receipt = load(title_receipt_path)
    require(len(title_receipt['compiledObjects']) == 219, 'All 219 title objects required')
    for compiled_object in title_receipt['compiledObjects']:
        if compiled_object.get('prebuilt'):
            continue  # linked on the release PC; part of the executable whose hash is checked below
        expect(Path(compiled_object['object']), compiled_object['objectSha256'])
        expect(Path(compiled_object['source']), compiled_object['sourceSha256'])
        if prebuilt:
            continue
        coff_result = subprocess.run(
            [
                str(readobj),
                '--file-headers',
                '--sections',
                '--symbols',
                compiled_object['object'],
            ],
            capture_output=True,
        )
        require(
            (
                coff_result.returncode == 0
                and not coff_result.stderr
                and b'IMAGE_FILE_MACHINE_AMD64' in coff_result.stdout
            ),
            f"Invalid title COFF object: {compiled_object['object']}",
        )
    if prebuilt:
        expect(title_output_root / TITLE, prebuilt_record['titleReceipt']['titleSha256'])
    else:
        link_response_path = title_output_root / 'responses/link.rsp'
        expect(link_response_path, title_receipt['executedLinkResponseSha256'])
        linked_objects = re.findall('"([^"\\n]+\\.obj)"', link_response_path.read_text())
        require(
            # Venom M0.4: the deterministic link names objects relative to the title work folder.
            [str((title_output_root / element).resolve()) for element in linked_objects]
            == [str(Path(element['object']).resolve()) for element in title_receipt['compiledObjects']],
            'Actual title link object vector differs',
        )
    expect(title_output_root / TITLE, title_receipt['titleSha256'])
    for name, expected_hash in title_receipt['runtimeFiles'].items():
        expect(title_output_root / name, expected_hash)
    hooks = {
        e['file']: e['afterSha256']
        for e in load(bound_title_recipe / 'author-hook-transforms.json')
    }
    if arguments.online:
        # Venom M0.4: the title regenerates with the M0.4 forms (and the M0.4 partition), so
        # its sources are checked against the already qualified M0.4 generator output byte for
        # byte; hooked files must match the authored-transform identity on their normalised form.
        sys.path.insert(0, str(NATIVE / 'title'))
        from venom_m04_codegen import normalized_sha256
        for name in expected_sources:
            title_file = title_output_root / 'project/generated/default' / name
            if name in hooks:
                actual = normalized_sha256(title_file.read_bytes())
                require(actual == hooks[name], f'M0.4 hooked source identity differs: {title_file}')
            elif name != 'codegen.partition.json':
                require(title_file.read_bytes() == (qualification / 'generated/default' / name).read_bytes(),
                        f'Title source differs from the qualified M0.4 generator output: {title_file}')
    else:
        for name, expected_hash in expected_sources.items():
            expect(title_output_root / 'project/generated/default' / name, hooks.get(name, expected_hash))
    if prebuilt:
        title_abi = {'titleSha256': title_receipt['titleSha256'], 'inspectedOnReleasePc': True}
    else:
        title_abi = inspect_abi(
            readobj,
            [
                title_output_root / TITLE,
                *[title_output_root / runtime_filename for runtime_filename in RUNTIME],
            ],
            logs_root / 'title-abi',
        )
        verify_runtime_imports(title_abi, expected_runtime_imports, TITLE)
    save(output_root / 'title-abi-receipt.json', title_abi)
    run_root = output_root / 'runs'
    user_data_root = output_root / 'user-data'
    run_root.mkdir(exist_ok=True)
    save_upgrade = prepare_saves(output_root, arguments.previous_output)
    print(f"save upgrade: {save_upgrade['status']}, {save_upgrade['filesPreserved']} files preserved", flush=True)
    powershell = shutil.which(arguments.powershell)
    require(bool(powershell), 'PowerShell 7 is required')
    if not arguments.install_root.exists():
        execute(
            'install',
            [
                powershell,
                '-NoProfile',
                '-NonInteractive',
                '-File',
                PACKAGE / 'Install-Local-TU2.ps1',
                '-InstallRoot',
                arguments.install_root,
                '-RuntimeRoot',
                title_output_root,
                '-GameDataRoot',
                arguments.game_data_root,
                '-UpdateDataRoot',
                arguments.update_data_root,
                '-AptToolsRoot',
                staged_apt,
                '-ContentToolRoot',
                content_tool_bin_root,
                '-RunRoot',
                run_root,
                '-DlcTitleRoot',
                arguments.dlc_title_root,
                '-UserDataRoot',
                user_data_root,
                '-RuntimeReceipt',
                title_receipt_path,
                '-ContentToolReceipt',
                helper_receipt_path,
                '-PythonExecutable',
                sys.executable,
                '-VenomVersion',
                release_version() or 'unknown',
            ],
        )
    require(
        Path(load(arguments.install_root / 'venom-install.json')['Paths']['AptToolsRoot']).resolve() == staged_apt.resolve(),
        ('Existing installation uses another APT root; preserve it and choose a fresh '
         '--install-root child'),
    )
    installed_launcher = arguments.install_root / 'Start-Installed-TU2.ps1'
    execute(
        'installed-preflight',
        [powershell, '-NoProfile', '-NonInteractive', '-File', installed_launcher, '-CheckOnly'],
    )
    write_play_command(output_root, powershell, installed_launcher)
    installed_config = load(arguments.install_root / 'venom-install.json')
    for name, expected_hash in installed_config['InstalledFiles'].items():
        expect(arguments.install_root / name, expected_hash)
    for entry in dlc_manifest:
        expect(user_data_root / '0000000000000000/45410915' / entry['Path'], entry['SHA256'])
    preparation_run_root = Path(installed_config['PreparationRun'])
    expect(
        preparation_run_root / 'offline-xp/boosts.big',
        'd7eb8297f20c58e1dc9d5e5699499816e2028fa33cba90ce39c65a544557df9f',
    )
    for name, expected_hash in [
        (
            'speech_eng_dlc_samples.sbr',
            '08b7bb2c4aa798669aaa14f0976cea4a0dc7f7871d886dfdcb5db382e6da4a2b',
        ),
        (
            'speech_eng_dlc_samples.sbs',
            '68f0609aa77d7c20234fe601774c2ab2e660c05cc7be0531947a37e4d1eaa654',
        ),
    ]:
        expect(preparation_run_root / 'legends-speech' / name, expected_hash)
    expect(retail_xex, input_identity['retailSha256'])
    expect(tu2_patch, input_identity['tu2Sha256'])
    for entry in dlc_manifest:
        expect(arguments.dlc_title_root / entry['Path'], entry['SHA256'])
    receipts = {
        name: digest(path)
        for (name, path) in {
            'inputs': output_root / 'pipeline-inputs.json',
            'aptTools': output_root / 'apt-tools-validation.json',
            'sdk': sdk_receipt_path,
            'sdkAbi': output_root / 'sdk-abi-receipt.json',
            'ownedCodegen': q_receipt,
            'contentTool': helper_receipt_path,
            'contentToolAbi': output_root / 'content-helper-abi-receipt.json',
            'titleBinding': binding_path,
            'title': title_receipt_path,
            'titleAbi': output_root / 'title-abi-receipt.json',
            'installedManifest': arguments.install_root / 'venom-install.json',
        }.items(
        )
    }
    pipeline_receipt = {
        'status': 'PASS_FULL_SOURCE_BUILD_AND_INSTALL_PREFLIGHT',
        'completedUtc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
        'runtimeRoot': str(title_output_root),
        'installedLauncher': str(installed_launcher),
        'titleSha256': digest(title_output_root / TITLE),
        'titleObjects': 219,
        'codegenMaterialsMatched': 431,
        'installedDlcFiles': len(dlc_manifest),
        'saveUpgrade': save_upgrade,
        'ownedInputsUnchanged': True,
        'publicTitleProfileUnchanged': True,
        'receiptHashes': receipts,
        'pipelineSourceSha256': digest(Path(__file__)),
        'resumed': arguments.resume,
        'executedPhases': current_phases,
        'prebuiltSha256': input_identity.get('prebuiltSha256'),
        'freshSdkBuild': 'sdk-build' in current_phases,
        'freshTitleBuild': 'title-build' in current_phases,
        'reusedCompletedBuildStages': [
            name
            for name in ('sdk-build', 'sdk-owned-codegen', 'content-helper-build', 'title-build')
            if name not in current_phases
        ],
        'gameLaunched': False,
        'runtimeTested': False,
        'published': False,
    }
    pipeline_receipt['updateInPlace'] = in_place
    pipeline_receipt['venomVersion'] = release_version()
    save(output_root / 'build-install-receipt.json', pipeline_receipt)
    print(json.dumps(pipeline_receipt, indent=2), flush=True)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, RuntimeError) as error:
        print(f'ERROR: {error}', file=sys.stderr, flush=True)
        raise SystemExit(1)

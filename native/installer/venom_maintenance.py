"""Verify, repair and update an existing Fight Night Champion Venom installation in place.

  verify  checks every release file of an installation (launcher scripts, runtime binaries
          against the install's build receipts, the title executable, overlay inputs, imported
          DLC, staged tools and receipts) and prints a report ending in RESULT: ALL MATCH or a
          list of what differs. Nothing is written except a JSON copy of the report in logs.
  repair  verifies, then restores or rebuilds only what differs (launcher files from the
          release copy, runtime/title/helper stages by rebuilding them from source, DLC by
          re-importing the verified owned files). Replaced items are moved into a backup folder.
  update  upgrades an older installation (v0.1.6 or later) to the release this file belongs to:
          keeps saves, settings, logs and run folders, moves everything it replaces into
          venom-backups/<time>-<old>-to-<new>/, rebuilds only the stages whose sources changed,
          installs the new launcher, migrates settings and verifies the result. A failed build
          restores the previous installation.

Never touched: user saves and profiles, venom-display-settings / venom-sbs-profile /
venom-sbs-preview (except a backed-up line-ending/format migration), runtime logs, run folders,
and the owned game, title update and DLC folders (read only).
"""
import argparse
from hashlib import file_digest
import ctypes
from ctypes import wintypes
import datetime
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:  # the embeddable Python does not add the script directory
    sys.path.insert(0, str(HERE))

TITLE = 'venom_fnc_tu2_dlc.exe'
RUNTIME_DLLS = ('rexruntimerd.dll', 'rexgpu-xenosrd.dll', 'TracyClientrd.dll')
# Files the installed launcher folder carries (v0.1.9+). Older installs list theirs in
# venom-install.json InstalledFiles; verify checks whatever the manifest pins.
LAUNCHER_FILES = ('Start-Installed-TU2.ps1', 'Start-Local-TU2.ps1', 'build-offline-xp-overlay.py',
                  'Build-SbsSettingsOverlay.py', 'Build-ButtonPrompts.py', 'Build-TrueStereoScrape.py', 'xenos_dxt.py', 'Owned-Dlc.ps1', 'owned-dlc-manifest.json',
                  'venom_maintenance.py', 'venom_updater.py', 'save_upgrade.py', 'venom-release.json')
# Start-Installed-TU2.ps1 of published releases (installs before v0.1.9 do not record a version).
KNOWN_LAUNCHERS = {
    '049D2DB0D0F38C8F1AC1F4680BB4DE2C2A985BDB47EA58298BB9F2B0280A3C53': 'v0.1.7',
    '501D5FE64BE4423178430B3C5EA25E679B7BB157B5D58CB15454E2F0F452A8B2': 'v0.1.8',
}
RETAIL_XEX = '90a698c71aa714e383ce092750ce767e07145f1ca38d8a9c9b3bd8005ea29ff6'
TU2_XEXP = '8429d60620012112285809e6b6545af646056b9fccba3d1b88bb71c32ea9a8ae'
GAME_FILES = {  # owned inputs the launcher requires (read only; never repaired)
    'default.xex': RETAIL_XEX,
    'data/xenon/shaders/adaptfixedshader.fxo': '95975518eaaa000e6148a5a59141627a3a48631bb8b98bae5617de6cd5a41109',
    'data/xenon/fe/game/screens/createboxer/boxergrowth/boosts.big': '2a464fadcf5e4a07de5a0eba2c16892b47656bacf96856b01323023057443330',
    'datadlc/dlc_pack1/dlc/data/xenon/loc/eng/speech/speech_eng_dlc_samples.sbr': '13ee8bf8835b9f6f11d6b9a4599d094bdb4452da3002df2471574d747f276d6e',
    'datadlc/dlc_pack1/dlc/data/xenon/loc/eng/speech/speech_eng_dlc_samples.sbs': '71c9602d5982f47f2095da6de1bff276e30739a6430a1ead78066d918b172dd2',
}
STOCK_FE_BIG = ('databigs/xenon/fe.big', 'f584ae369a1e9a80040161324b4dde67f23d15f234032e17515454775a25cad0')
DLC_REL = Path('0000000000000000/45410915')
SETTINGS_FILES = ('venom-sbs-profile', 'venom-display-settings')
STATE_DIRS_KEPT = ('user-data', 'runs', 'temp', 'venom-backups')
EXIT_DIFFER = 3
EXIT_RUNNING = 4


# ----------------------------------------------------------------------------- helpers
def digest(path):
    with Path(path).open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def load(path):
    return json.loads(Path(path).read_text(encoding='utf-8-sig'))


def save_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + '.tmp')
    temp.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')
    os.replace(temp, path)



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


def now_stamp():
    return datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%d-%H%M%S')


def version_key(text):
    match = re.fullmatch(r'v?(\d+)\.(\d+)\.(\d+)(?:-(.+))?', (text or '').strip())
    if not match:
        return None
    major, minor, patch, pre = match.groups()
    # A plain release sorts after its own prereleases (v0.2.0-rc1 < v0.2.0).
    return (int(major), int(minor), int(patch), 0 if pre else 1, pre or '')


def is_private_test(version):
    """v0.1.12-online-test: a private test build (prerelease part ending in 'test', such as
    v0.1.12-online-test). The updater never offers one, and an installer of one never updates another
    install in place. v0.1.13: an installed test build is offered (and updated to) newer public releases,
    which supersede it."""
    key = version_key(version)
    return bool(key and key[4] and re.search(r'(^|[.-])test$', key[4]))


def package_online(native):
    """v0.1.13: a release package whose venom-release.json says "online": true is built with the
    deterministic online profile (Build-Install-Venom.py --online), by a fresh install and by update /
    repair alike, so every install of that release has the same online build fingerprint."""
    marker = Path(native) / 'installer' / 'venom-release.json'
    try:
        return bool(load(marker).get('online')) if marker.is_file() else False
    except (OSError, ValueError):
        return False


def package_version(native=None):
    """Version of a release package: PACKAGE-MANIFEST.json (release ZIP) or venom-release.json."""
    native = Path(native or HERE.parent)
    manifest = native.parent / 'PACKAGE-MANIFEST.json'
    if manifest.is_file():
        try:
            version = load(manifest).get('releaseVersion')
            if version_key(version):
                return version
        except (OSError, ValueError):
            pass
    marker = native / 'installer' / 'venom-release.json'
    if marker.is_file():
        version = load(marker).get('version')
        if version_key(version):
            return version
    return None


def tree_digest(root, exclude=()):
    """Order-independent digest of a folder's relative paths and file hashes."""
    root = Path(root)
    entries = []
    for path in sorted(p for p in root.rglob('*') if p.is_file()):
        rel = path.relative_to(root).as_posix()
        if rel in exclude or '__pycache__' in rel:
            continue
        entries.append(f'{rel}\0{digest(path)}')
    from hashlib import sha256
    return sha256('\n'.join(entries).encode('utf-8')).hexdigest()


def running_title_processes(runtime_root=None):
    """PIDs of venom_fnc_tu2_dlc.exe processes, optionally only those started from runtime_root."""
    found = []
    psapi = ctypes.WinDLL('psapi')
    kernel = ctypes.WinDLL('kernel32')
    kernel.OpenProcess.restype = wintypes.HANDLE
    pids = (wintypes.DWORD * 8192)()
    needed = wintypes.DWORD()
    if not psapi.EnumProcesses(ctypes.byref(pids), ctypes.sizeof(pids), ctypes.byref(needed)):
        return found
    for pid in pids[:needed.value // ctypes.sizeof(wintypes.DWORD)]:
        handle = kernel.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
        if not handle:
            continue
        try:
            buffer = ctypes.create_unicode_buffer(32768)
            size = wintypes.DWORD(len(buffer))
            if kernel.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(size)):
                image = Path(buffer.value)
                if image.name.lower() == TITLE:
                    if runtime_root is None or str(image.parent).casefold() == str(Path(runtime_root)).casefold():
                        found.append(int(pid))
        finally:
            kernel.CloseHandle(handle)
    return found


# ----------------------------------------------------------------------------- install model
class Install:
    def __init__(self, launcher_dir):
        self.launcher = Path(launcher_dir).resolve()
        self.manifest_path = self.launcher / 'venom-install.json'
        self.manifest = load(self.manifest_path)
        if self.manifest.get('Format') != 1:
            raise ValueError(f'Unsupported Venom installation manifest: {self.manifest_path}')
        self.paths = {k: Path(v) for k, v in self.manifest.get('Paths', {}).items() if v}
        self.output = self.launcher.parent
        self.receipt_path = self.output / 'build-install-receipt.json'
        self.receipt = load(self.receipt_path) if self.receipt_path.is_file() else None
        self.inputs_path = self.output / 'pipeline-inputs.json'
        self.inputs = load(self.inputs_path) if self.inputs_path.is_file() else None
        if self.inputs and self.receipt and self.receipt.get('status') == 'PASS_FULL_SOURCE_BUILD_AND_INSTALL_PREFLIGHT':
            self.kind = 'source-build'
        elif (self.launcher / 'venom-local-install-receipt.json').is_file():
            self.kind = 'local-copy'  # v0.1.6 "existing build" installs
        else:
            self.kind = 'custom'      # hand-made or test launcher folder: launcher + runtime checks only
        self.version = self.detect_version()

    def detect_version(self):
        recorded = self.manifest.get('VenomVersion')
        if version_key(recorded):
            return recorded
        launcher = self.launcher / 'Start-Installed-TU2.ps1'
        if launcher.is_file():
            known = KNOWN_LAUNCHERS.get(digest(launcher).upper())
            if known:
                return known
        if self.kind == 'local-copy':
            return 'v0.1.6'
        return 'unknown'

    @property
    def user_data(self):
        return self.paths.get('UserDataRoot', self.output / 'user-data')

    def describe(self):
        return f'{self.output} ({self.kind}, {self.version})'


def find_install(path):
    """Accept a launcher folder, an install output folder, or a builds folder with one active install."""
    path = Path(path).resolve()
    if (path / 'venom-install.json').is_file():
        return Install(path)
    if (path / 'installed' / 'venom-install.json').is_file():
        return Install(path / 'installed')
    if path.is_dir():
        candidates = discover_installs(path)
        if len(candidates) == 1:
            return candidates[0]
        if candidates:
            listing = '\n'.join(f'  {c.output}' for c in candidates)
            raise ValueError(f'Several Venom installs were found. Choose one with --install:\n{listing}')
    raise ValueError(f'No Venom installation found at {path}')


def discover_installs(builds):
    """Installs directly below a builds folder, minus ones superseded by a newer side-by-side upgrade."""
    found = []
    try:
        children = sorted(Path(builds).iterdir())
    except OSError:
        return found
    for child in children:
        if child.name.startswith('.') or not (child / 'installed' / 'venom-install.json').is_file():
            continue
        try:
            found.append(Install(child / 'installed'))
        except (OSError, ValueError, KeyError):
            continue
    superseded = set()
    for install in found:
        receipt = install.user_data / '.venom-save-upgrade.json'
        if receipt.is_file():
            try:
                superseded.update(str(a).casefold() for a in load(receipt).get('ancestors', []))
            except (OSError, ValueError):
                pass
    return [i for i in found if str(i.output).casefold() not in superseded]


# ----------------------------------------------------------------------------- verify
class Report:
    def __init__(self, install, title):
        self.install = install
        self.title = title
        self.rows = []

    def add(self, group, name, status, detail='', action=None):
        self.rows.append({'group': group, 'name': str(name), 'status': status,
                          'detail': detail, 'action': action})

    def file(self, group, name, path, expected, action=None):
        path = Path(path)
        if not expected or not re.fullmatch('[0-9a-fA-F]{64}', expected):
            self.add(group, name, 'UNKNOWN', f'no recorded hash for {path}', action)
        elif not path.is_file():
            self.add(group, name, 'MISSING', str(path), action)
        else:
            actual = digest(path)
            if actual == expected.lower():
                self.add(group, name, 'OK', actual[:16])
            else:
                self.add(group, name, 'DIFF', f'expected {expected.lower()[:16]} found {actual[:16]} ({path})', action)

    @property
    def problems(self):
        return [r for r in self.rows if r['status'] not in ('OK', 'WARN')]

    @property
    def warnings(self):
        return [r for r in self.rows if r['status'] == 'WARN']

    def actions(self):
        return sorted({r['action'] for r in self.problems if r['action']})

    def text(self):
        lines = [f'Venom verify: {self.install.describe()}', f'  launcher: {self.install.launcher}', '']
        width = max((len(r['group']) for r in self.rows), default=8)
        for row in self.rows:
            tag = f"[{row['status']}]".ljust(10)
            extra = f"  {row['detail']}" if row['status'] not in ('OK', 'WARN') else ''
            fix = f"  -> {row['action']}" if row['status'] != 'OK' and row['action'] else ''
            lines.append(f"{tag}{row['group'].ljust(width)}  {row['name']}{extra}{fix}")
        lines.append('')
        for row in self.warnings:
            lines.append(f"Warning: {row['name']}: {row['detail']}")
        problems = self.problems
        if not problems:
            lines.append(f'RESULT: ALL MATCH ({len(self.rows)} checks)')
        else:
            lines.append(f'RESULT: {len(problems)} OF {len(self.rows)} CHECKS DIFFER')
            manual = [r for r in problems if r['action'] == 'manual']
            fixable = [r for r in problems if r['action'] and r['action'] != 'manual']
            if fixable:
                lines.append('  Repair restores/rebuilds: ' + ', '.join(sorted({r['action'] for r in fixable})))
            if manual:
                lines.append('  Needs your attention (owned files are never modified): ' +
                             ', '.join(r['name'] for r in manual))
        return '\n'.join(lines)

    def as_json(self):
        return {'format': 1, 'install': str(self.install.output), 'launcher': str(self.install.launcher),
                'kind': self.install.kind, 'version': self.install.version, 'title': self.title,
                'checkedUtc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
                'rows': self.rows, 'allMatch': not self.problems, 'actions': self.actions()}


def verify(install, package_native=None):
    """Check every release file of `install`. package_native: a release `native` folder of the
    same version, compared too when given (files are restored from it on repair)."""
    report = Report(install, 'verify')
    m = install.manifest
    # 1. Launcher folder: each file against venom-install.json, and against the release copy.
    release = release_source(install, package_native)
    for name, expected in sorted(m.get('InstalledFiles', {}).items()):
        report.file('launcher', name, install.launcher / name, expected, 'reinstall-launcher')
        if release is not None and (release / 'installer' / name).is_file() and \
                digest(release / 'installer' / name) != (expected or '').lower():
            report.add('launcher', f'{name} (release copy)', 'DIFF',
                       f'installed manifest pins {str(expected)[:16]}, release {release} has another file',
                       'reinstall-launcher')
    if install.version not in ('unknown',) and version_key(install.version) >= version_key('v0.1.9'):
        for name in LAUNCHER_FILES:
            if name not in m.get('InstalledFiles', {}):
                report.add('launcher', name, 'MISSING', 'not pinned in venom-install.json', 'reinstall-launcher')
    if install.kind == 'source-build':
        report.file('receipt', 'venom-install.json', install.manifest_path,
                    install.receipt['receiptHashes'].get('installedManifest'), 'reinstall-launcher')
    # 2. Receipt pins used by the launcher.
    for name in ('RuntimeReceipt', 'ContentToolReceipt'):
        stage = 'rebuild-title' if name == 'RuntimeReceipt' else 'rebuild-content-tool'
        path = install.paths.get(name)
        report.file('receipt', name, path or install.launcher / '?', m.get('InstalledReceiptHashes', {}).get(name),
                    stage if install.kind == 'source-build' else 'manual')
    if install.kind == 'source-build':
        stage_for = {'sdk': 'rebuild-sdk', 'sdkAbi': 'rebuild-sdk', 'ownedCodegen': 'rebuild-sdk',
                     'contentTool': 'rebuild-content-tool', 'contentToolAbi': 'rebuild-content-tool',
                     'titleBinding': 'rebuild-title', 'title': 'rebuild-title', 'titleAbi': 'rebuild-title',
                     'aptTools': 'restage-apt-tools', 'inputs': 'manual', 'installedManifest': None}
        paths = receipt_paths(install)
        for key, expected in sorted(install.receipt['receiptHashes'].items()):
            if key == 'installedManifest':
                continue
            report.file('receipt', key, paths.get(key, install.output / f'?{key}'), expected, stage_for.get(key, 'manual'))
    # 3. Runtime binaries against the build receipts.
    runtime = install.paths.get('RuntimeRoot')
    receipt_file = install.paths.get('RuntimeReceipt')
    if runtime and receipt_file and receipt_file.is_file():
        build = load(receipt_file)
        title_fix = 'rebuild-title' if install.kind == 'source-build' else 'manual'
        report.file('runtime', TITLE, runtime / TITLE, build.get('titleSha256'), title_fix)
        for name in RUNTIME_DLLS:
            report.file('runtime', name, runtime / name, build.get('runtimeFiles', {}).get(name), title_fix)
        if len(build.get('compiledObjects', [])) != 219 or build.get('inputs', {}).get('retailXex') != RETAIL_XEX:
            report.add('runtime', 'build-receipt.json', 'DIFF', 'does not bind 219 objects to the retail/TU2 inputs', title_fix)
    else:
        report.add('runtime', 'build-receipt.json', 'MISSING', str(receipt_file), 'manual')
    helper_receipt = install.paths.get('ContentToolReceipt')
    if helper_receipt and helper_receipt.is_file():
        helper = load(helper_receipt)
        tools = install.paths.get('ContentToolRoot')
        fix = 'rebuild-content-tool' if install.kind == 'source-build' else 'manual'
        for name, expected in sorted(helper.get('ToolFiles', {}).items()):
            report.file('helper', name, tools / name, expected, fix)
    if install.kind == 'source-build':
        sdk_receipt = install.output / 'sdk' / 'sdk-build-receipt.json'
        if sdk_receipt.is_file():
            sdk = load(sdk_receipt)
            report.file('sdk', Path(sdk['cli']).name, sdk['cli'], sdk.get('cliSha256'), 'rebuild-sdk')
            for name, expected in sorted(sdk.get('dllSha256', {}).items()):
                report.file('sdk', name, Path(sdk['runtimeBundle']) / name, expected, 'rebuild-sdk')
    # 4. Staged APT tools (overlay builders) against the source lock.
    apt = install.paths.get('AptToolsRoot')
    if apt:
        lock_path = apt / 'source-lock.json'
        if lock_path.is_file():
            lock = load(lock_path)
            fix = 'restage-apt-tools' if install.kind == 'source-build' else 'manual'
            for name, expected in sorted({**lock.get('BundledSha256', {}), **lock.get('AdditionalSha256', {})}.items()):
                report.file('apt-tools', name, apt / name, expected, fix)
            if release is not None and (release / 'installer/apt-tools/source-lock.json').is_file() and \
                    digest(lock_path) != digest(release / 'installer/apt-tools/source-lock.json'):
                report.add('apt-tools', 'source-lock.json', 'DIFF', 'differs from the release copy', fix)
        else:
            report.add('apt-tools', 'source-lock.json', 'MISSING', str(lock_path), 'restage-apt-tools')
    # 5. Owned overlay/launch inputs (read only).
    game = install.paths.get('GameDataRoot')
    update = install.paths.get('UpdateDataRoot')
    if game:
        for rel, expected in GAME_FILES.items():
            report.file('game', rel, game / rel, expected, 'manual')
        # Optional: a modded fe.big only means the launcher skips the DISPLAY menu (or uses
        # -StockFeBigPath), so it is a warning, not a failed check.
        fe_big = game / STOCK_FE_BIG[0]
        if fe_big.is_file() and digest(fe_big) == STOCK_FE_BIG[1]:
            report.add('game', STOCK_FE_BIG[0], 'OK')
        else:
            report.add('game', STOCK_FE_BIG[0], 'WARN',
                       'not the stock file; the DISPLAY menu needs -StockFeBigPath <unmodified fe.big>')
        sibling = game / 'default.xexp'
        if sibling.exists():
            report.file('game', 'default.xexp (game-root copy)', sibling, TU2_XEXP, 'manual')
    if update:
        report.file('update', 'default.xexp', update / 'default.xexp', TU2_XEXP, 'manual')
    # 6. DLC imported into the user data by the installer (52 manifest files, incl. the Legends
    #    package the DISPLAY menu is generated from). Saves next to it are never checked.
    dlc_manifest = install.launcher / 'owned-dlc-manifest.json'
    if dlc_manifest.is_file():
        fix = 'reimport-dlc' if dlc_source(install) else 'manual'
        for entry in load(dlc_manifest):
            report.file('dlc', entry['Path'], install.user_data / DLC_REL / entry['Path'], entry['SHA256'], fix)
    # 7. Portable Python identity (if the installer prepared one).
    python = install.paths.get('PythonExecutable')
    if python:
        marker = python.parent / 'venom-python-sha256.txt'
        if marker.is_file():
            report.file('python', python.name, python, marker.read_text().strip(), 'manual')
        elif not python.is_file():
            report.add('python', python.name, 'MISSING', str(python), 'manual')
    return report


def receipt_paths(install):
    out = install.output
    return {
        'inputs': out / 'pipeline-inputs.json',
        'aptTools': out / 'apt-tools-validation.json',
        'sdk': out / 'sdk/sdk-build-receipt.json',
        'sdkAbi': out / 'sdk-abi-receipt.json',
        'ownedCodegen': out / 'codegen-qualification/codegen-qualification-receipt.json',
        'contentTool': out / 'content-tool/content-tool-receipt.json',
        'contentToolAbi': out / 'content-helper-abi-receipt.json',
        'titleBinding': out / 'bound-title-recipe/recipe-binding-receipt.json',
        'title': out / 'title/build-receipt.json',
        'titleAbi': out / 'title-abi-receipt.json',
        'installedManifest': install.manifest_path,
    }


def release_source(install, package_native=None):
    """A release `native` folder with the same version as the install, if one is available."""
    candidates = []
    if package_native is not None:
        candidates.append(Path(package_native))
    if version_key(install.version):
        candidates.append(release_cache(install) / f'venom-release-{install.version}' / 'native')
    for native in candidates:
        if (native / 'installer').is_dir() and package_version(native) == install.version:
            return native
    return None


def release_cache(install):
    return install.output.parent / '.venom-inputs'


def dlc_source(install):
    """The owned DLC folder used at install time, if it still matches the manifest."""
    if install.inputs:
        root = Path(install.inputs['args'].get('dlc_title_root', ''))
        manifest = install.launcher / 'owned-dlc-manifest.json'
        if root.is_dir() and manifest.is_file():
            return root
    return None


def write_report(install, report):
    logs = install.output / 'logs'
    try:
        logs.mkdir(exist_ok=True)
        path = logs / f'venom-{report.title}-{now_stamp()}.json'
        save_json(path, report.as_json())
        return path
    except OSError:
        return None


# ----------------------------------------------------------------------------- backup / restore
class Backup:
    def __init__(self, install, label):
        self.install = install
        self.root = install.output / 'venom-backups' / f'{now_stamp()}-{label}'
        self.root.mkdir(parents=True)
        self.moved = []     # (original, backup)
        self.copied = []
        self.record = {'format': 1, 'install': str(install.output), 'label': label,
                       'createdUtc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
                       'fromVersion': install.version, 'moved': [], 'copied': []}

    def move(self, path):
        path = Path(path)
        if not path.exists():
            return
        rel = path.relative_to(self.install.output)
        target = self.root / 'moved' / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        os.rename(path, target)
        self.moved.append((path, target))
        self.record['moved'].append({'path': rel.as_posix(), 'dir': target.is_dir(),
                                     'sha256': digest(target) if target.is_file() else None})
        self.flush()

    def copy(self, path):
        path = Path(path)
        if not path.is_file():
            return
        try:
            rel = path.relative_to(self.install.output)
        except ValueError:
            rel = Path('external') / path.name
        target = self.root / 'copied' / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
        self.copied.append((path, target))
        self.record['copied'].append({'path': str(path), 'sha256': digest(target)})
        self.flush()

    def restore(self):
        """Put moved items back (after a failed rebuild). New partial items go to failed-new/."""
        failed = self.root / 'failed-new'
        for original, target in reversed(self.moved):
            if original.exists():
                parked = failed / original.relative_to(self.install.output)
                parked.parent.mkdir(parents=True, exist_ok=True)
                os.rename(original, parked)
            os.rename(target, original)
        self.record['restored'] = True
        self.flush()

    def flush(self):
        save_json(self.root / 'backup-manifest.json', self.record)


# ----------------------------------------------------------------------------- planning
def plan_stages(install, native):
    """Which build stages of a source-build install must be rebuilt for the release at `native`."""
    out = install.output
    stale = set()
    reasons = {}
    inputs = install.inputs or {}

    def mark(stage, why):
        stale.add(stage)
        reasons.setdefault(stage, why)

    sdk_lock = digest(native / 'sdk/sdk-source-lock.json')
    import_lock = digest(native / 'installer/runtime-import-lock.json')
    base_profile = digest(native / 'title/title-build-profile.json')
    if install.kind != 'source-build':
        for stage in ('sdk', 'content-tool', 'title'):
            mark(stage, f'{install.kind} install has no source-build stages')
    else:
        # v0.1.13: an online release needs a deterministic SDK stage (--online); a kept stage of the
        # other kind is refused by Build-Install-Venom.py, so rebuild everything instead.
        if bool((inputs.get('args') or {}).get('online')) != package_online(native):
            mark('sdk', 'online (deterministic) build profile changed')
        if inputs.get('sdkLockSha256') != sdk_lock:
            mark('sdk', 'SDK source lock / patches changed')
        if inputs.get('runtimeImportLockSha256') != import_lock:
            mark('sdk', 'runtime import lock changed')
        q = out / 'codegen-qualification/codegen-qualification-receipt.json'
        if not q.is_file() or load(q).get('expectedSourceHashesSha256') != digest(native / 'title/codegen-source-hashes.json'):
            mark('sdk', 'codegen qualification hashes changed')
        helper = out / 'content-tool/content-tool-receipt.json'
        if 'sdk' in stale:
            mark('content-tool', 'SDK is rebuilt')
        elif not helper.is_file():
            mark('content-tool', 'no content helper receipt')
        else:
            record = load(helper)
            if record.get('SourceSha256') != digest(native / 'content-tool/fnc_content.cpp'):
                mark('content-tool', 'content helper source changed')
            elif record.get('BuildProfileSha256') != base_profile:
                mark('content-tool', 'title build profile changed')
            elif tree_digest(native / 'content-tool') != stored_tree(install, 'content-tool'):
                if stored_tree(install, 'content-tool') is not None:
                    mark('content-tool', 'content helper build files changed')
        recipe = out / 'bound-title-recipe'
        if 'sdk' in stale:
            mark('title', 'SDK is rebuilt')
        elif not (recipe / 'recipe-binding-receipt.json').is_file():
            mark('title', 'no bound title recipe')
        elif load(recipe / 'recipe-binding-receipt.json').get('baseProfileSha256') != base_profile:
            mark('title', 'title build profile changed')
        elif tree_digest(native / 'title', exclude=('title-build-profile.json',)) != \
                tree_digest(recipe, exclude=('title-build-profile.json', 'recipe-binding-receipt.json')
                            + RECIPE_TOOLCHAIN_COPIES):
            mark('title', 'title sources changed (hooks, manifests or build script)')
        else:
            for name in RECIPE_TOOLCHAIN_COPIES:
                kept = recipe / name
                if kept.is_file() and (not (native / 'sdk' / name).is_file() or
                                       digest(kept) != digest(native / 'sdk' / name)):
                    mark('title', 'title toolchain files changed')
                    break
    return stale, reasons


# v0.1.15: an online (--online) build copies these SDK toolchain files into the bound title recipe, so
# comparing the recipe with the package's native/title always differed and every update rebuilt the
# title (about 30 minutes) even when no title source changed. They are compared with native/sdk instead.
RECIPE_TOOLCHAIN_COPIES = ('venom-toolchain-files.json', 'venom-toolchain-lock.json', 'venom_toolchain.py')


def stored_tree(install, folder):
    path = install.output / 'venom-release-receipt.json'
    if path.is_file():
        return load(path).get('trees', {}).get(folder)
    return None


STAGE_ITEMS = {
    'sdk': ('sdk', 'sdk-abi-receipt.json', 'codegen-qualification'),
    'content-tool': ('content-tool', 'content-helper-abi-receipt.json'),
    'title': ('bound-title-recipe', 'title', 'title-abi-receipt.json'),
}
ALWAYS_REPLACED = ('pipeline-inputs.json', 'build-install-receipt.json', 'commands.json',
                   'apt-tools-validation.json', 'logs')


# ----------------------------------------------------------------------------- user data guard
def user_inventory(install):
    from save_upgrade import save_inventory
    root = install.user_data
    return {k.as_posix(): v for k, v in save_inventory(root).items()} if root.is_dir() else {}


def migrate_settings(install, backup, log):
    """Normalise saved settings to the current format (LF, valid values). Backs up first."""
    changed = []
    root = install.user_data
    rules = {
        'venom-sbs-profile': (r'VENOM_SBS_1\n(on|off)\n(\d|10)\n(\d|10)\n?', 'VENOM_SBS_1\n{1}\n{2}\n{3}\n'),
        'venom-display-settings': (r'VENOM_DISPLAY_1\n(30|60|120|144)\n([123])\n?', 'VENOM_DISPLAY_1\n{1}\n{2}\n'),
    }
    for name, (pattern, template) in rules.items():
        path = root / name
        if not path.is_file():
            continue
        raw = path.read_bytes()
        text = raw.decode('utf-8', 'replace').lstrip('﻿').replace('\r\n', '\n').replace('\r', '\n')
        match = re.fullmatch(pattern, text.strip('\n') + '\n') or re.fullmatch(pattern, text)
        if not match:
            log(f'  settings: {name} has an unknown format; left unchanged')
            continue
        normalized = template.format(None, *match.groups()).encode('utf-8')
        if normalized != raw:
            backup.copy(path)
            temp = path.with_name(name + '.venom-tmp')
            temp.write_bytes(normalized)
            os.replace(temp, path)
            changed.append(name)
            log(f'  settings: {name} migrated (backup kept)')
    return changed


def rewrite_cmd_launchers(install, backup, log):
    """v0.1.6 'Play Venom*.cmd' files: the new launcher has no Fullscreen mode (use Borderless)."""
    for cmd in sorted(install.output.glob('Play Venom*.cmd')):
        text = cmd.read_text(encoding='utf-8', errors='replace')
        new = text.replace('-WindowMode Fullscreen', '-WindowMode Borderless')
        if new != text:
            backup.copy(cmd)
            cmd.write_text(new, encoding='utf-8')
            log(f'  launcher shortcut: {cmd.name} now starts Borderless (Fullscreen was removed)')


# ----------------------------------------------------------------------------- build driver
def load_quick(native):
    spec = importlib.util.spec_from_file_location('venom_quick_install', native / 'installer/Quick-Install-Venom.py')
    module = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str(native / 'installer'))
    spec.loader.exec_module(module)
    return module


def interactive_console():
    """v0.1.13: True only when stdin is a real console a player can answer in (not a pipe or NUL)."""
    if sys.stdin is None:
        return False
    try:
        if not sys.stdin.isatty():
            return False
        import msvcrt
        handle = msvcrt.get_osfhandle(sys.stdin.fileno())
        mode = wintypes.DWORD()
        return bool(ctypes.WinDLL('kernel32').GetConsoleMode(wintypes.HANDLE(handle), ctypes.byref(mode)))
    except (OSError, ValueError, AttributeError, ImportError):
        return False


def dialogs_allowed():
    """v0.1.13: Windows dialogs for an update without a console (the game's UPDATE GAME row).
    VENOM_NO_DIALOGS=1 keeps the plain non-interactive stop (automation)."""
    return os.environ.get('VENOM_NO_DIALOGS') != '1'


def ask_dialog(text):
    """A topmost Yes/No Windows dialog titled "Venom update"; True for Yes. Tests replace this function."""
    MB_YESNO, MB_ICONQUESTION, MB_SETFOREGROUND, MB_TOPMOST, IDYES = 0x4, 0x20, 0x10000, 0x40000, 6
    try:
        user32 = ctypes.WinDLL('user32')
        user32.MessageBoxW.argtypes = (wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.UINT)
        return user32.MessageBoxW(None, text, 'Venom update',
                                  MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST) == IDYES
    except (OSError, AttributeError):
        return False


def sdk_license_dialog(log):
    """ask() for Quick-Install-Venom.ensure_windows_sdk: shown after Microsoft's license file (the first,
    0.1 MB download) has arrived, before the rest of the SDK is downloaded."""
    def ask(license_path, pins, root):
        size = sum(c['size'] for c in pins['cabinets']) / 2**20
        try:
            os.startfile(str(license_path))  # opens Microsoft's license (.rtf) for reading beside the dialog
        except (OSError, AttributeError):
            pass
        release, _, servicing = str(pins['servicing']).rpartition('.')
        text = (f'The Venom Online build needs Microsoft\'s Windows SDK {release} (servicing {servicing}) exactly, '
                'and the one on this PC differs or is missing.\n\n'
                f'Setup will download exactly that SDK from Microsoft ({size:.0f} MB, {len(pins["cabinets"])} files, '
                f'every file checked) into\n{root}\nwithout installing it.\n\n'
                f'Microsoft\'s Windows SDK license terms (opened for you, and written to the update log):\n'
                f'{license_path}\n\n'
                'Do you accept Microsoft\'s license?\n\n'
                'Yes: download the SDK and continue the update.\n'
                'No: stop now; nothing is changed and your current Venom version is kept.')
        log('  asking for Microsoft\'s Windows SDK license in a dialog (no console)')
        return ask_dialog(text)
    return ask


def build_tools_dialog(version, error):
    return ask_dialog(
        f'{error}\n\nVenom {version} builds the Venom Online version, which needs these Microsoft tools.\n\n'
        'Open Microsoft\'s Visual Studio Build Tools installer now with exactly these components? It is '
        'downloaded from Microsoft (signature checked); Microsoft\'s installer opens and asks you to confirm '
        'and accept its license. The update continues when it closes.\n\n'
        'No: stop now; nothing is changed and your current Venom version is kept.')


def microsoft_tools_problem(error, native):
    """v0.1.13: a clear message for missing Microsoft tools / Windows SDK license in an update or repair
    (nothing has been changed when this is raised)."""
    version = package_version(native) or 'this release'
    return RuntimeError(
        f'{error}\nVenom {version} could not be installed: it builds the Venom Online (deterministic) version, '
        'which needs the exact Microsoft C++ Build Tools and Windows SDK, and Microsoft\'s Windows SDK license '
        'must be accepted before the SDK is downloaded. Nothing was changed; the installed version is kept. '
        'To continue: start VenomInstaller.exe from the new release download, choose your game files and this '
        'Venom Builds folder, click Install C++ Build Tools (this accepts the license and updates in place), '
        'or run Start-Installed-TU2.ps1 -Update in a PowerShell window and answer y to the license question.')


def resolve_build_args(install, native, log, consent=False):
    """Owned inputs and tools for a rebuild, from the original invocation where still valid.
    v0.1.13: exactly like a fresh install (Quick-Install-Venom.py): Microsoft tools checked (and, with
    consent, Microsoft's Build Tools installer started), and for an online release --online plus the
    pinned Windows SDK (VENOM_WINSDK_ROOT). consent = the player's --install-build-tools choice, which
    also accepts Microsoft's Windows SDK license; without it the license is asked on a console, and a
    non-interactive update stops here with a clear message before anything is changed."""
    quick = load_quick(native)
    cache = release_cache(install)
    cache.mkdir(exist_ok=True)
    args = dict((install.inputs or {}).get('args', {}))
    game = Path(args.get('game_data_root') or install.paths['GameDataRoot'])
    update = Path(args.get('update_data_root') or install.paths['UpdateDataRoot'])
    if digest(game / 'default.xex') != RETAIL_XEX:
        raise ValueError(f'The game folder recorded by this install no longer has the retail default.xex: {game}')
    if digest(update / 'default.xexp') != TU2_XEXP:
        raise ValueError(f'The update folder recorded by this install no longer has the TU2 update: {update}')
    dlc = Path(args['dlc_title_root']) if args.get('dlc_title_root') else None
    manifest = load(native / 'installer/owned-dlc-manifest.json')

    def dlc_ok(root):
        return root is not None and root.is_dir() and all(
            (root / e['Path']).is_file() and digest(root / e['Path']) == e['SHA256'].lower() for e in manifest)
    if not dlc_ok(dlc):
        # v0.1.6 installs or a moved DLC folder: copy the verified import out of the user data.
        imported = install.user_data / DLC_REL
        if not dlc_ok(imported):
            raise ValueError('The owned DLC folder used at install time is gone and the imported copy is incomplete.')
        dlc = cache / 'dlc-import-45410915'
        if not dlc_ok(dlc):
            log(f'  staging the verified imported DLC into {dlc}')
            for entry in manifest:
                target = dlc / entry['Path']
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(imported / entry['Path'], target)
            if not dlc_ok(dlc):
                raise ValueError('The staged DLC copy failed verification.')
    online = package_online(native)
    # Questions (start Microsoft's Build Tools installer? accept the Windows SDK license?) are asked on a
    # real console. Without one (the game's UPDATE GAME row, VenomInstaller; a NUL stdin also reports
    # isatty()) they are asked in a Windows dialog; with VENOM_NO_DIALOGS=1 an unanswered question stops the
    # update before anything is downloaded or changed.
    stdin = sys.stdin
    console = consent or interactive_console()
    dialogs = not console and dialogs_allowed()
    if not console:
        sys.stdin = None
    sdk_root = None
    try:
        try:
            quick.ensure_microsoft_tools(consent, cache / 'build-tools')
        except quick.MissingMicrosoftTools as error:
            if not dialogs:
                raise
            log(f'  {error}')
            log('  asking whether to open Microsoft\'s Build Tools installer in a dialog (no console)')
            if not build_tools_dialog(package_version(native) or 'this release', error):
                raise
            quick.ensure_microsoft_tools(True, cache / 'build-tools')  # Yes: as the Install C++ Build Tools button
        if online:
            # Same as a fresh install: the deterministic build uses the pinned Windows SDK (the installed
            # one when it matches, else the private copy in the installer cache, downloaded after the license).
            sdk_root = quick.ensure_windows_sdk(cache, consent, sdk_license_dialog(log) if dialogs else None)
    except quick.MissingMicrosoftTools as error:
        raise microsoft_tools_problem(error, native) from None
    finally:
        sys.stdin = stdin
    if online:
        log('  build: Venom Online deterministic build (--online' +
            (f', Windows SDK {sdk_root}' if sdk_root is not None else ', installed Windows SDK') + ')')
    tools = quick.compiler_tools(cache, False)
    env = dict(os.environ, PATH=str(tools['git'].parent) + os.pathsep + os.environ.get('PATH', ''))
    env.pop('VENOM_WINSDK_ROOT', None)
    if sdk_root is not None:
        env['VENOM_WINSDK_ROOT'] = str(sdk_root)
    index = int(env.get('GIT_CONFIG_COUNT', '0'))
    env[f'GIT_CONFIG_KEY_{index}'] = 'core.longpaths'
    env[f'GIT_CONFIG_VALUE_{index}'] = 'true'
    env['GIT_CONFIG_COUNT'] = str(index + 1)
    recorded_sdk = Path(args['sdk_checkout']) if args.get('sdk_checkout') else None
    sdk = None
    if recorded_sdk and recorded_sdk.is_dir():
        probe = subprocess.run([str(tools['git']), '-C', str(recorded_sdk), 'cat-file', '-e',
                                quick.SDK['revision'] + '^{commit}'], env=env, capture_output=True)
        if probe.returncode == 0:
            sdk = recorded_sdk
    if sdk is None:
        sdk = quick.sdk_checkout(tools['git'], cache, env)
    # v0.1.17: older installs recorded the old fixed default of 2; use the whole PC instead.
    jobs = str(max(int(args.get('jobs') or 2), auto_jobs()))
    build = {'sdk-checkout': sdk, 'game-data-root': game, 'update-data-root': update,
             'dlc-title-root': dlc, 'output': install.output, 'jobs': jobs,
             **{k: tools[k] for k in ('clang23', 'clang22', 'cmake', 'ninja', 'powershell')}}
    if online:
        build['online'] = True  # a flag (no value), as Quick-Install-Venom.py passes it
    return build, env


def run_build(install, native, build_args, env, log, ui=None):
    entry = ("import runpy,sys; from pathlib import Path; script=sys.argv.pop(1); "
             "sys.argv[0]=script; sys.path.insert(0,str(Path(script).parent)); "
             "runpy.run_path(script,run_name='__main__')")
    cmd = [sys.executable, '-u', '-B', '-c', entry, str(native / 'installer/Build-Install-Venom.py')]
    for name, value in build_args.items():
        if value is True:
            cmd.append('--' + name)
        elif value is not False and value is not None:
            cmd.extend(('--' + name, str(value)))
    cmd.append('--update-in-place')
    log('  running: Build-Install-Venom.py --update-in-place' + (' --online' if build_args.get('online') else '') +
        ' (this can take a while)')
    if ui is None or not ui.enabled:
        completed = subprocess.run(cmd, env=env, cwd=str(install.output.parent), check=False)
        return completed.returncode
    # v0.1.15: the output still goes to the console / update log, and each line feeds the update window.
    with subprocess.Popen(cmd, env=env, cwd=str(install.output.parent), stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace', bufsize=1) as proc:
        for line in proc.stdout:
            print(line, end='', flush=True)
            ui.build_line(line)
        return proc.wait()


def keep_release_copy(install, native, version, log):
    """Keep this release's source (no binaries) beside the cache so verify/repair work offline."""
    target = release_cache(install) / f'venom-release-{version}'
    if not target.exists():
        temp = target.with_name(target.name + '.tmp')
        if temp.exists():
            shutil.rmtree(temp)
        shutil.copytree(native, temp / 'native', ignore=shutil.ignore_patterns('__pycache__', '*.exe'))
        os.rename(temp, target)
        log(f'  release copy kept for verify/repair: {target}')
    trees = {name: tree_digest(native / name) for name in ('installer', 'sdk', 'title', 'content-tool')}
    save_json(install.output / 'venom-release-receipt.json',
              {'format': 1, 'version': version, 'releaseCopy': str(target), 'trees': trees,
               'writtenUtc': datetime.datetime.now(datetime.timezone.utc).isoformat()})


# ----------------------------------------------------------------------------- update window (v0.1.15)
# An update started by the game's UPDATE GAME row shows a "Venom update" window with a progress bar
# instead of a console. When the update took less than AUTOSTART_SECONDS the game starts again by
# itself; otherwise the window offers OPEN GAME and the new launcher does not start the game on its own.
AUTOSTART_SECONDS = 300
NO_AUTOSTART_MARKER = 'venom-update-no-autostart.txt'
# Rough minutes per rebuilt stage (a 2026 desktop CPU), for the progress bar only.
STAGE_MINUTES = {'sdk': 14.0, 'content-tool': 2.0, 'title': 25.0}
REUSED_TITLE_MINUTES = 2.0   # v0.1.17: most game files are copied from the old build
BUILD_STEPS = {
    'sdk-build': 'Rebuilding the engine (the long part)',
    'content-tool': 'Rebuilding the content helper',
    'title-build': 'Rebuilding the game (the long part)',
    'codegen': 'Rebuilding the game (the long part)',
    'installed-preflight': 'Checking the new version',
}


def started_by_game():
    """True when the game's UPDATE GAME row started this update (the launcher's -UpdateAfterPid)."""
    if os.environ.get('VENOM_UPDATE_UI') == '1':
        return True
    if os.environ.get('VENOM_UPDATE_UI') == '0':
        return False
    try:  # older launchers: the updater (our parent process) was started with --after-pid
        out = subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command',
                              f'(Get-CimInstance Win32_Process -Filter "ProcessId={os.getppid()}").CommandLine'],
                             capture_output=True, text=True, timeout=20,
                             creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        return '--after-pid' in (out.stdout or '')
    except (OSError, subprocess.SubprocessError):
        return False


class UpdateUi:
    """Writes the progress file the window reads; does nothing when the window is not wanted."""

    def __init__(self, install, native, enabled):
        self.enabled = enabled and dialogs_allowed()
        self.t0 = datetime.datetime.now(datetime.timezone.utc)
        self.expected = 3.0
        self.build_started = None
        run_root = Path(install.paths.get('RunRoot') or (install.output / 'runs'))
        self.run_root = run_root
        self.path = run_root / 'venom-update-progress.json'
        self.data = {'format': 1, 'state': 'running', 'from': install.version,
                     'to': package_version(native) or '', 'step': 'Preparing the update',
                     'detail': '', 'percent': 2, 'estimate': '', 'autostart': False,
                     'startedUtc': self.t0.isoformat(), 'finishedUtc': None,
                     'launcher': str(install.launcher / 'Start-Installed-TU2.ps1'),
                     'shell': shutil.which('pwsh.exe') or '', 'log': ''}
        if not self.enabled:
            return
        try:
            run_root.mkdir(parents=True, exist_ok=True)
            (run_root / NO_AUTOSTART_MARKER).unlink(missing_ok=True)
            self.write()
            script = run_root / 'Venom-UpdateWindow.ps1'  # the package folder is deleted after the update
            shutil.copyfile(native / 'installer' / 'Venom-UpdateWindow.ps1', script)
            # Its own hidden console (CREATE_NO_WINDOW): with DETACHED_PROCESS Windows PowerShell exits at once.
            flags = getattr(subprocess, 'CREATE_NEW_PROCESS_GROUP', 0) | getattr(subprocess, 'CREATE_NO_WINDOW', 0)
            subprocess.Popen(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-WindowStyle', 'Hidden',
                              '-File', str(script), '-ProgressFile', str(self.path)],
                             creationflags=flags, close_fds=True, stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            # The console of an older launcher stays open behind the window: minimise it.
            console = ctypes.windll.kernel32.GetConsoleWindow()
            if console:
                ctypes.windll.user32.ShowWindow(console, 6)  # SW_MINIMIZE
        except OSError as error:
            print(f'(update window not shown: {error})', flush=True)
            self.enabled = False

    def write(self):
        if not self.enabled:
            return
        tmp = self.path.with_suffix('.tmp')
        try:
            tmp.write_text(json.dumps(self.data), encoding='utf-8')
            os.replace(tmp, self.path)
        except OSError:
            pass

    def plan(self, stale, reuse_title=False):
        minutes = dict(STAGE_MINUTES, **({'title': REUSED_TITLE_MINUTES} if reuse_title else {}))
        self.expected = 3.0 + sum(minutes.get(s, 0) for s in stale)
        self.data['estimate'] = ('about 2 minutes' if self.expected <= 4 else
                                 f'usually about {int(round(self.expected / 5.0) * 5)} minutes')
        self.write()

    def step(self, text, percent=None, detail=None):
        self.data['step'] = text
        if detail is not None:
            self.data['detail'] = detail
        if percent is not None:
            self.data['percent'] = percent
        self.write()

    def build_line(self, line):
        if not self.enabled:
            return
        if self.build_started is None:
            self.build_started = datetime.datetime.now(datetime.timezone.utc)
        head = line.split(':', 1)[0].strip()
        if head in BUILD_STEPS and BUILD_STEPS[head] != self.data['step']:
            self.data['step'] = BUILD_STEPS[head]
        minutes = (datetime.datetime.now(datetime.timezone.utc) - self.t0).total_seconds() / 60.0
        self.data['percent'] = int(min(95, 8 + 87 * minutes / max(self.expected, 1.0)))
        text = line.strip()
        if text:
            self.data['detail'] = text[:140]
        self.write()

    def finish(self, ok, detail=''):
        end = datetime.datetime.now(datetime.timezone.utc)
        seconds = (end - self.t0).total_seconds()
        limit = float(os.environ.get('VENOM_UPDATE_AUTOSTART_SECONDS', AUTOSTART_SECONDS))
        self.data.update({'state': 'done' if ok else 'failed', 'finishedUtc': end.isoformat(),
                          'percent': 100 if ok else 0, 'detail': detail,
                          'autostart': bool(ok and seconds < limit)})
        if self.enabled and ok and not self.data['autostart']:
            # The launcher started next (the old launcher's relaunch) leaves the game to OPEN GAME.
            try:
                (self.run_root / NO_AUTOSTART_MARKER).write_text(end.isoformat(), encoding='utf-8')
            except OSError:
                pass
        self.write()


# ----------------------------------------------------------------------------- operations
def ensure_not_running(install):
    runtime = install.paths.get('RuntimeRoot')
    pids = running_title_processes(runtime)
    if pids:
        raise RuntimeError(f'Close the game first (Venom PID {", ".join(map(str, pids))} is running from this install).')


def do_update(install, native, log, force=False, dry_run=False, mode='update', actions=None, consent=False, ui=None):
    """Upgrade or repair `install` in place with the release at `native`."""
    new_version = package_version(native) or 'unknown'
    old_version = install.version
    log(f'Install: {install.describe()}')
    log(f'Release: {new_version} ({native})')
    if mode == 'update':
        old_key, new_key = version_key(old_version), version_key(new_version)
        if old_key and new_key and old_key > new_key and not force:
            raise ValueError(f'The installed {old_version} is newer than this release {new_version}.')
        if old_key and new_key and old_key == new_key and not force:
            log('Already up to date; verifying instead.')
            return None
    if install.kind == 'custom':
        raise ValueError('This launcher folder was not made by the Venom installer (no build receipt); '
                         'update and repair need an installer-made install.')
    stale, reasons = (plan_stages(install, native) if mode == 'update'
                      else repair_stages(install, actions or []))
    log('Plan:')
    for stage in ('sdk', 'content-tool', 'title'):
        log(f'  {stage:12} {"REBUILD - " + reasons[stage] if stage in stale else "keep (unchanged)"}')
    log('  launcher     REPLACE (new launcher, settings and saves kept)')
    online = package_online(native)
    if online:
        log('  build        Venom Online deterministic build (--online, pinned toolchain and Windows SDK)')
    if dry_run:
        return {'dryRun': True, 'from': old_version, 'to': new_version, 'rebuild': sorted(stale), 'reasons': reasons,
                'online': online}
    if ui:
        ui.plan(stale, reuse_title='sdk' not in stale and (install.output / 'title/build-receipt.json').is_file())
        ui.step('Checking build tools', 5)
    ensure_not_running(install)
    # Resolve owned inputs, tools, the Windows SDK (online) and the SDK source before anything is moved.
    build_args, env = resolve_build_args(install, native, log, consent)
    before = user_inventory(install)
    backup = Backup(install, f'{old_version}-to-{new_version}' if mode == 'update' else f'repair-{old_version}')
    log(f'Backup folder: {backup.root}')
    try:
        for stage in ('sdk', 'content-tool', 'title'):
            if stage in stale:
                for item in STAGE_ITEMS[stage]:
                    backup.move(install.output / item)
        if install.kind == 'local-copy':
            backup.move(install.output / 'runtime')
        backup.move(install.output / 'apt-tools')
        for item in ALWAYS_REPLACED:
            backup.move(install.output / item)
        if (install.output / 'venom-release-receipt.json').is_file():
            backup.copy(install.output / 'venom-release-receipt.json')
        backup.move(install.launcher)
        old_title = backup.root / 'moved' / 'title'
        if ('title' in stale and 'sdk' not in stale and (old_title / 'build-receipt.json').is_file()
                and os.environ.get('VENOM_UPDATE_REUSE') != '0'):
            # v0.1.17: unchanged game files are copied from the old build instead of recompiled.
            build_args = dict(build_args, **{'reuse-title-from': old_title})
            log(f'  reuse        unchanged compiled game files from {old_title}')
        if ui:
            ui.step('Rebuilding the game (the long part)' if 'title' in stale else 'Installing the new version', 8)
        code = run_build(install, native, build_args, env, log, ui)
        if code != 0:
            raise RuntimeError(f'Build-Install-Venom.py failed with exit code {code}; see {install.output / "logs"}')
    except BaseException as error:
        log(f'FAILED: {error}')
        log('Restoring the previous installation...')
        backup.restore()
        after = user_inventory(install)
        log('  previous installation restored; saves and settings ' +
            ('unchanged.' if after == before else 'CHANGED during the attempt (see backup).'))
        raise
    fresh = Install(install.launcher)
    if ui:
        ui.step('Keeping your saves and settings', 96)
    migrated = migrate_settings(fresh, backup, log)
    rewrite_cmd_launchers(fresh, backup, log)
    keep_release_copy(fresh, native, new_version, log)
    after = user_inventory(fresh)
    unchanged = {k: v for k, v in before.items() if k not in migrated}
    still = {k: after.get(k) for k in unchanged}
    preserved = still == unchanged
    record = {'format': 1, 'mode': mode, 'from': old_version, 'to': new_version,
              'completedUtc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
              'rebuilt': sorted(stale), 'reasons': reasons, 'backup': str(backup.root),
              'userFilesBefore': len(before), 'userFilesAfter': len(after),
              'userFilesPreserved': preserved, 'settingsMigrated': migrated}
    history_path = install.output / 'venom-update-receipt.json'
    history = load(history_path) if history_path.is_file() else {'format': 1, 'history': []}
    history['history'].append(record)
    save_json(history_path, history)
    backup.record['result'] = record
    backup.flush()
    if not preserved:
        raise RuntimeError('User files changed during the update; compare with the backup folder.')
    log(f'{mode.capitalize()} complete: {old_version} -> {new_version}; {len(before)} user files kept unchanged.')
    return record


def repair_stages(install, actions):
    stale, reasons = set(), {}
    for action, stage in (('rebuild-sdk', 'sdk'), ('rebuild-content-tool', 'content-tool'), ('rebuild-title', 'title')):
        if action in actions:
            stale.add(stage)
            reasons[stage] = 'verify found a difference'
    if 'sdk' in stale:
        stale.update({'content-tool', 'title'})
        reasons.setdefault('content-tool', 'SDK is rebuilt')
        reasons.setdefault('title', 'SDK is rebuilt')
    return stale, reasons


def reimport_dlc(install, log):
    source = dlc_source(install)
    manifest = load(install.launcher / 'owned-dlc-manifest.json')
    target_root = install.user_data / DLC_REL
    fixed = 0
    for entry in manifest:
        src, dst = source / entry['Path'], target_root / entry['Path']
        expected = entry['SHA256'].lower()
        if dst.is_file() and digest(dst) == expected:
            continue
        if digest(src) != expected:
            raise ValueError(f'Owned DLC source differs from the manifest: {src}')
        dst.parent.mkdir(parents=True, exist_ok=True)
        temp = dst.with_name(dst.name + '.venom-tmp')
        shutil.copy2(src, temp)
        if digest(temp) != expected:
            raise ValueError(f'DLC copy failed verification: {dst}')
        if dst.exists():
            stamp = now_stamp()
            parked = install.output / 'venom-backups' / f'{stamp}-dlc-repair' / DLC_REL / entry['Path']
            parked.parent.mkdir(parents=True, exist_ok=True)
            os.rename(dst, parked)
        os.replace(temp, dst)
        fixed += 1
    log(f'  DLC: {fixed} file(s) restored from {source}')


def do_repair(install, native, log, dry_run=False, consent=False):
    report = verify(install, native)
    actions = report.actions()
    log(report.text())
    if not report.problems:
        return report, None
    manual = [r for r in report.problems if r['action'] in (None, 'manual')]
    if manual:
        log('Some differences are in your own files and are not repaired: ' +
            ', '.join(r['name'] for r in manual))
    if dry_run:
        log('Dry run: repair would apply ' + ', '.join(a for a in actions if a != 'manual'))
        return report, None
    if 'reimport-dlc' in actions:
        ensure_not_running(install)
        reimport_dlc(install, log)
    needs_build = {'rebuild-sdk', 'rebuild-content-tool', 'rebuild-title', 'restage-apt-tools',
                   'reinstall-launcher'} & set(actions)
    record = None
    if needs_build:
        if native is None or package_version(native) != install.version:
            raise ValueError(f'Repair needs the {install.version} release files. Run the {install.version} '
                             'installer, or update to the newest release.')
        record = do_update(install, native, log, mode='repair', actions=actions, consent=consent)
    return report, record


# ----------------------------------------------------------------------------- CLI
def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('mode', choices=('verify', 'repair', 'update', 'version'))
    parser.add_argument('--install', type=Path, required=True,
                        help='Installed launcher folder, install output folder, or builds folder.')
    parser.add_argument('--package', type=Path, default=HERE.parent,
                        help='Release `native` folder to compare with / update from (default: this one).')
    parser.add_argument('--dry-run', action='store_true', help='Plan only; change nothing.')
    parser.add_argument('--force', action='store_true', help='Update even when the versions are equal.')
    parser.add_argument('--json', type=Path, help='Also write the verify report to this file.')
    # v0.1.13: the same choice as Quick-Install-Venom.py --install-build-tools (VenomInstaller's Install C++
    # Build Tools): start Microsoft's Build Tools installer if needed and accept Microsoft's Windows SDK license.
    parser.add_argument('--install-build-tools', action='store_true',
                        help='Update/repair: start Microsoft\'s Build Tools installer when the C++ tools are missing '
                             'and accept Microsoft\'s Windows SDK license for an online build.')
    args = parser.parse_args(argv)
    install = find_install(args.install)
    native = args.package.resolve()
    if not (native / 'installer').is_dir():
        native = None

    def log(text):
        print(text, flush=True)

    if args.mode == 'version':
        print(json.dumps({'install': str(install.output), 'kind': install.kind, 'version': install.version,
                          'package': package_version(native) if native else None}))
        return 0
    if args.mode == 'verify':
        report = verify(install, native if native and package_version(native) == install.version else None)
        log(report.text())
        saved = write_report(install, report)
        if args.json:
            save_json(args.json, report.as_json())
        if saved:
            log(f'Report: {saved}')
        return 0 if not report.problems else EXIT_DIFFER
    if args.mode == 'repair':
        same = native if native and package_version(native) == install.version else release_source(install)
        report, _ = do_repair(install, same, log, dry_run=args.dry_run, consent=args.install_build_tools)
        write_report(install, report)
        if args.dry_run or not report.problems:
            return 0 if not report.problems else EXIT_DIFFER
        final = verify(Install(install.launcher), same)
        log('')
        log(final.text())
        write_report(Install(install.launcher), final)
        return 0 if not final.problems else EXIT_DIFFER
    # update
    if native is None:
        raise ValueError('Update needs a release package (--package).')
    ui = None if args.dry_run else UpdateUi(install, native, started_by_game())
    try:
        record = do_update(install, native, log, force=args.force, dry_run=args.dry_run,
                           consent=args.install_build_tools, ui=ui)
        if args.dry_run:
            print(json.dumps(record, indent=2))
            return 0
        if ui:
            ui.step('Checking the installed files', 98)
        final = verify(Install(install.launcher), native)
    except BaseException as error:
        if ui:
            ui.finish(False, str(error)[:300])
        raise
    log('')
    log(final.text())
    write_report(Install(install.launcher), final)
    if ui:
        ui.finish(True)
    return 0 if not final.problems else EXIT_DIFFER


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except RuntimeError as error:
        print(f'ERROR: {error}', file=sys.stderr)
        raise SystemExit(EXIT_RUNNING if 'Close the game' in str(error) else 1)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        raise SystemExit(1)

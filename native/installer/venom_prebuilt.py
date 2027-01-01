"""The ready-made parts of a Venom release (native/prebuilt) and the Microsoft Visual C++ runtime check.

With these parts setup needs no Microsoft C++ Build Tools, Windows SDK, CMake, Ninja, Git or SDK download.
native/title/build-prebuilt.py makes the folder on the release PC.
"""
import ctypes
from hashlib import file_digest
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

NATIVE = Path(__file__).resolve().parent.parent
RUNTIME_MINIMUM = (14, 44)  # the engine is built with the MSVC 14.44 C++ library
RUNTIME_FILES = ('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_atomic_wait.dll')


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def folder(native=NATIVE):
    """native/prebuilt of this release, or None for a source-only package."""
    path = Path(native) / 'prebuilt'
    return path if (path / 'prebuilt.json').is_file() else None


def identity(native=NATIVE):
    path = folder(native)
    return digest(path / 'prebuilt.json') if path else None


def load_record(path):
    return json.loads((path / 'prebuilt.json').read_text(encoding='utf-8'))


def verify(path):
    """Every ready-made file must be the one the release was packed with."""
    record = load_record(path)
    for name, item in record['files'].items():
        file = path / name
        if not file.is_file():
            raise ValueError(f'A file of this release is missing: {file}. Antivirus software may have removed it. '
                             'Extract the release ZIP again and run setup from there.')
        if digest(file) != item['sha256']:
            raise ValueError(f'A file of this release is damaged: {file}. Download the release again.')
    return record


def save(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')


def copy_files(source, target, names):
    target.mkdir(parents=True)
    for name, expected in names.items():
        shutil.copyfile(source / name, target / name)
        if digest(target / name) != expected:
            raise ValueError(f'{name} was not copied correctly to {target}.')


def stage_engine(prebuilt, output):
    """output/sdk: the release's engine files and a build receipt with this install's folders."""
    record, sdk = load_record(prebuilt), output / 'sdk'
    bundle, receipt = sdk / 'sdk-bundle', record['sdkReceipt']
    copy_files(prebuilt / 'engine', bundle, {**receipt['dllSha256'], 'rexgluerd.exe': receipt['cliSha256']})
    save(sdk / 'sdk-build-receipt.json',
         {**receipt, 'prebuiltSha256': digest(prebuilt / 'prebuilt.json'),
          'cli': str(bundle / 'rexgluerd.exe'), 'runtimeBundle': str(bundle)})


def stage_content_tool(prebuilt, output):
    record, root = load_record(prebuilt), output / 'content-tool'
    dlls = record['sdkReceipt']['dllSha256']
    names = {'fnc_content.exe': record['files']['engine/fnc_content.exe']['sha256'],
             **{name: dlls[name] for name in ('rexruntimerd.dll', 'TracyClientrd.dll')}}
    copy_files(prebuilt / 'engine', root / 'tools', names)
    save(root / 'content-tool-receipt.json',
         {**record['contentToolReceipt'], 'ToolRoot': str(root / 'tools'), 'ToolFiles': names,
          'SdkBuildReceiptSha256': digest(output / 'sdk/sdk-build-receipt.json'),
          'PrebuiltSha256': digest(prebuilt / 'prebuilt.json'), 'GameLaunched': False})


# ----------------------------------------------------------------------------- Visual C++ runtime
def file_version(path):
    """(major, minor) of a Windows file, or None."""
    api = ctypes.WinDLL('version')
    size = api.GetFileVersionInfoSizeW(str(path), None)
    if not size:
        return None
    data, value, length = ctypes.create_string_buffer(size), ctypes.c_void_p(), ctypes.c_uint()
    if not api.GetFileVersionInfoW(str(path), 0, size, data) or \
            not api.VerQueryValueW(data, '\\', ctypes.byref(value), ctypes.byref(length)):
        return None
    high = ctypes.cast(value, ctypes.POINTER(ctypes.c_uint32))[2]
    return high >> 16, high & 0xFFFF


def missing_runtime():
    """Runtime files that are absent or too old for this release."""
    system = Path(os.environ.get('SystemRoot', 'C:/Windows')) / 'System32'
    return [name for name in RUNTIME_FILES
            if not (system / name).is_file() or (file_version(system / name) or (0, 0)) < RUNTIME_MINIMUM]


def ensure_runtime(prebuilt, log_folder, allow_window=True, say=print):
    """Install Microsoft's Visual C++ runtime when it is missing. Microsoft's own installer window opens:
    it shows the license, waits for the player's Install click, and asks for administrator permission."""
    missing = missing_runtime()
    if not missing:
        say('Microsoft Visual C++ runtime: found.')
        return
    say('Microsoft Visual C++ runtime: missing or too old (' + ', '.join(missing) + ').')
    setup = prebuilt / 'runtime/vc_redist.x64.exe'
    if digest(setup) != load_record(prebuilt)['files']['runtime/vc_redist.x64.exe']['sha256']:
        raise RuntimeError('The Visual C++ runtime installer in this release is damaged. Download the release again.')
    if not allow_window:
        raise RuntimeError(f'Venom needs the Microsoft Visual C++ runtime. Run {setup}, then start setup again.')
    log_folder.mkdir(parents=True, exist_ok=True)
    log = log_folder / f'vc-runtime-{time.strftime("%Y%m%d-%H%M%S")}.log'
    say("Opening Microsoft's Visual C++ runtime installer. Accept Microsoft's license there and click Install; "
        'Windows then asks for permission. Setup continues when it closes.')
    code = subprocess.run([str(setup), '/install', '/norestart', '/log', str(log)], check=False).returncode
    code &= 0xFFFFFFFF
    where = f' Microsoft\'s log: {log}'
    if code in (1602, 0x80070642):
        raise RuntimeError("Microsoft's Visual C++ runtime installer was closed before it finished. Venom cannot run "
                           'without it. Start setup again and click Install in that window.' + where)
    if code in (1618, 0x80070652):
        raise RuntimeError('Windows is busy with another installation. Let it finish, then start setup again.' + where)
    if missing_runtime():
        if code in (3010, 1641):
            raise RuntimeError('The Visual C++ runtime needs a Windows restart. Restart, then start setup again.' + where)
        raise RuntimeError(f"Microsoft's Visual C++ runtime installer failed (code {code}).{where}")
    say('Microsoft Visual C++ runtime: installed.')

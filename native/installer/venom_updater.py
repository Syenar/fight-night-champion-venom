"""Check GitHub for a newer Fight Night Champion Venom release and update an install in place.

  check   asks the GitHub Releases API (read only, no credentials) for the newest release of
          Syenar/fight-night-champion-venom, prereleases included, compares it with the installed
          version and prints/writes the result (exit 0 up to date, 10 update available,
          2 no internet, 1 other error).
  update  checks, downloads the release's Windows installer ZIP to a temporary folder, verifies
          its SHA-256 against the digest GitHub publishes for the asset (and every file against
          the package manifest inside it), extracts it and runs its in-place update
          (venom_maintenance.py update): saves, settings and user data are kept, everything that
          is replaced is backed up. --zip/--sha256 update from a local file instead.
  stage   (v0.1.16, the game's UPDATE GAME row, while the game runs) checks, downloads and verifies
          the newer release like `update`, extracts it to <builds folder>/.venom-update/<install> and plans the
          update (dry run); nothing installed changes. The status becomes "ready".
  apply   (v0.1.16, the launcher before the game starts) installs a prepared release with its
          in-place update; does nothing when none is prepared.

Status file format (LF): VENOM_UPDATE_1, state, latest version, installed version, checked UTC,
message. States: up_to_date, available, offline, error, checking, updating, ready (prepared).
"""
import argparse
import datetime
from hashlib import sha256
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import zipfile

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import venom_maintenance as vm  # noqa: E402

REPOSITORY = 'Syenar/fight-night-champion-venom'
API = f'https://api.github.com/repos/{REPOSITORY}/releases?per_page=30'
EXIT_AVAILABLE = 10
EXIT_OFFLINE = 2
MAX_ZIP = 256 * 1024 * 1024


def say(text):
    print(text, flush=True)


def write_status(path, state, latest='', installed='', message=''):
    if not path:
        return
    path = Path(path)
    stamp = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat()
    text = '\n'.join(['VENOM_UPDATE_1', state, latest or '', installed or '', stamp,
                      ' '.join(str(message).split())[:300]]) + '\n'
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        temp = path.with_name(path.name + f'.{os.getpid()}.tmp')
        temp.write_bytes(text.encode('utf-8'))
        os.replace(temp, path)
    except OSError as error:
        say(f'(could not write the status file {path}: {error})')


def request(url, timeout):
    headers = {'User-Agent': 'Venom-Updater', 'Accept': 'application/vnd.github+json',
               'X-GitHub-Api-Version': '2022-11-28'}
    return urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=timeout)


def latest_release(api_url, timeout):
    """Newest non-draft release (prereleases included) that has a Windows installer ZIP."""
    with request(api_url, timeout) as response:
        releases = json.loads(response.read().decode('utf-8'))
    best = None
    for release in releases:
        tag = release.get('tag_name', '')
        key = vm.version_key(tag)
        if release.get('draft') or key is None or vm.is_private_test(tag):
            # v0.1.12-online-test: private test builds are never offered, even if one were published
            # (v0.1.13 and later are normal releases with Venom Online and are offered).
            continue
        wanted = f'Venom-{tag}-Windows-installer.zip'
        asset = next((a for a in release.get('assets', []) if a.get('name') == wanted), None)
        if asset is None:
            continue
        if best is None or key > best[0]:
            best = (key, release, asset)
    if best is None:
        raise LookupError('No published Venom release with a Windows installer was found.')
    return best[1], best[2]


# ----------------------------------------------------------------------------- v0.1.16 prepared release
PENDING_DIR = '.venom-update'


def pending_root(install):
    # Beside the install, not inside it: Build-Install-Venom.py refuses a package inside its output.
    # <builds folder>/.venom-update/<install folder name> (the launcher reads the same path).
    output = install.launcher.parent
    return output.parent / PENDING_DIR / output.name


def verify_package(package):
    manifest = json.loads((package / 'PACKAGE-MANIFEST.json').read_text(encoding='utf-8'))
    for member in manifest.get('members', []):
        path = package / member['path']
        if not path.is_file() or sha256(path.read_bytes()).hexdigest() != member['sha256']:
            raise ValueError(f'Prepared release file differs from its package manifest: {member["path"]}')
    return manifest


def clear_pending(install, why=''):
    root = pending_root(install)
    if root.exists():
        if why:
            say(f'Removing the prepared release ({why}).')
        shutil.rmtree(root, ignore_errors=True)


def pending_release(install):
    """The prepared release record, or None (a prepared release that is not newer is removed)."""
    record_path = pending_root(install) / 'pending.json'
    if not record_path.is_file():
        return None
    try:
        record = json.loads(record_path.read_text(encoding='utf-8'))
        tag = record['tag']
        package = pending_root(install) / record.get('package', 'package')
    except (OSError, ValueError, KeyError, TypeError):
        clear_pending(install, 'unreadable record')
        return None
    new_key, old_key = vm.version_key(tag), vm.version_key(install.version)
    if new_key is None or (old_key is not None and new_key <= old_key and not vm.is_private_test(install.version)):
        clear_pending(install, f'{tag} is not newer than the installed {install.version}')
        return None
    if not (package / 'native' / 'installer' / 'venom_maintenance.py').is_file():
        clear_pending(install, 'incomplete')
        return None
    record['packagePath'] = package
    return record


def check(install, api_url, timeout, status_file):
    installed = install.version
    # v0.1.13: a private test install (such as v0.1.12-online-test) is offered newer public releases
    # (they supersede the test); see the version comparison below.
    write_status(status_file, 'checking', '', installed, 'Checking GitHub for a newer Venom release.')
    try:
        release, asset = latest_release(api_url, timeout)
    except urllib.error.HTTPError as error:
        message = f'GitHub answered HTTP {error.code} ({error.reason}).'
        if error.code in (403, 429):
            message += ' The anonymous API rate limit may be reached; try again later.'
        write_status(status_file, 'error', '', installed, message)
        return 'error', None, None, message
    except (urllib.error.URLError, TimeoutError, OSError) as error:
        message = f'No connection to GitHub ({getattr(error, "reason", error)}).'
        write_status(status_file, 'offline', '', installed, message)
        return 'offline', None, None, message
    except (LookupError, ValueError) as error:
        write_status(status_file, 'error', '', installed, str(error))
        return 'error', None, None, str(error)
    tag = release['tag_name']
    new_key, old_key = vm.version_key(tag), vm.version_key(installed)
    if old_key is not None and vm.is_private_test(installed):
        # A test build of v0.1.12 is replaced only by a newer version number (v0.1.13+), never by the
        # same-numbered public release (v0.1.12, which sorts after its own prereleases).
        old_key = old_key[:3] + (1, '')
    if old_key is not None and new_key <= old_key:
        message = f'Venom {installed} is up to date (newest published release: {tag}).'
        state = 'up_to_date'
    else:
        message = f'Venom {tag} is available (installed: {installed}).'
        state = 'available'
        pending = pending_release(install)
        if pending is not None and pending['tag'] == tag:
            # v0.1.16: already downloaded and prepared; the next start of the game installs it.
            message = f'Venom {tag} is ready; restart the game to install it (installed: {installed}).'
            state = 'ready'
    write_status(status_file, state, tag, installed, message)
    return state, release, asset, message


def download(asset, folder, timeout):
    target = folder / asset['name']
    size = int(asset.get('size') or 0)
    if size > MAX_ZIP:
        raise ValueError(f'The release asset is unexpectedly large ({size} bytes).')
    say(f'Downloading {asset["name"]} ({size / 1048576:.1f} MB)...')
    done, shown, hasher = 0, -1, sha256()
    with request(asset['browser_download_url'], timeout) as response, target.open('wb') as stream:
        while True:
            chunk = response.read(1 << 20)
            if not chunk:
                break
            done += len(chunk)
            if done > MAX_ZIP:
                raise ValueError('The download is larger than any Venom installer.')
            hasher.update(chunk)
            stream.write(chunk)
            percent = int(done * 100 / size) if size else -1
            if percent >= 0 and percent // 10 != shown:
                shown = percent // 10
                say(f'  {percent:3d}%  {done / 1048576:.1f} MB')
    if size and done != size:
        raise ValueError(f'Download incomplete: {done} of {size} bytes.')
    return target, hasher.hexdigest()


def safe_extract(archive, destination):
    """Extract a release ZIP; refuses absolute, parent-relative and drive paths."""
    with zipfile.ZipFile(archive) as bundle:
        total = 0
        for info in bundle.infolist():
            name = info.filename
            parts = PurePosixPath(name).parts
            if (not name or name.startswith('/') or '\\' in name or ':' in name or
                    any(p in ('', '.', '..') for p in parts)):
                raise ValueError(f'Unsafe path in the release ZIP: {name!r}')
            total += info.file_size
            if total > 4 * MAX_ZIP:
                raise ValueError('The release ZIP expands to an unexpected size.')
        bundle.extractall(destination)
    manifest_path = destination / 'PACKAGE-MANIFEST.json'
    if not manifest_path.is_file():
        raise ValueError('The release ZIP has no PACKAGE-MANIFEST.json.')
    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    for member in manifest.get('members', []):
        path = destination / member['path']
        if not path.is_file() or sha256(path.read_bytes()).hexdigest() != member['sha256']:
            raise ValueError(f'Release file differs from its package manifest: {member["path"]}')
    return manifest


def run_package_update(install, package_root, extra):
    native = package_root / 'native'
    script = native / 'installer' / 'venom_maintenance.py'
    if not script.is_file():
        raise ValueError('The downloaded release has no in-place updater (venom_maintenance.py).')
    cmd = [sys.executable, '-u', '-B', str(script), 'update', '--install', str(install.launcher),
           '--package', str(native), *extra]
    say('Running the in-place update from the new release...')
    return subprocess.run(cmd, cwd=str(install.output.parent), check=False).returncode


def wait_for_pid(pid, seconds=120):
    import ctypes
    kernel = ctypes.WinDLL('kernel32')
    kernel.OpenProcess.restype = ctypes.c_void_p
    handle = kernel.OpenProcess(0x00100000, False, int(pid))  # SYNCHRONIZE
    if not handle:
        return True
    try:
        say(f'Waiting for the game (PID {pid}) to close...')
        return kernel.WaitForSingleObject(ctypes.c_void_p(handle), int(seconds * 1000)) == 0
    finally:
        kernel.CloseHandle(ctypes.c_void_p(handle))


def stage(install, args):
    """v0.1.16: download, verify and plan the newer release while the game runs; install nothing."""
    state, release, asset, message = check(install, args.api_url, args.timeout, args.status_file)
    say(message)
    if state == 'ready':
        return 0
    if state != 'available':
        return {'up_to_date': 0, 'offline': EXIT_OFFLINE}.get(state, 1)
    tag = release['tag_name']
    published = (asset.get('digest') or '')
    if not published.startswith('sha256:'):
        write_status(args.status_file, 'error', tag, install.version,
                     'GitHub publishes no SHA-256 digest for this release; it is not installed.')
        return 1
    expected = published.removeprefix('sha256:').lower()
    clear_pending(install, 'replaced by a new download')
    root = pending_root(install)
    try:
        root.mkdir(parents=True, exist_ok=True)
        write_status(args.status_file, 'updating', tag, install.version, f'Preparing Venom {tag} (download).')
        archive, actual = download(asset, root, args.timeout)
        say(f'SHA-256: {actual}')
        if actual != expected:
            raise ValueError(f'Checksum mismatch: expected {expected}, downloaded {actual}.')
        say('Checksum verified.')
        write_status(args.status_file, 'updating', tag, install.version, f'Preparing Venom {tag} (checking files).')
        package = root / 'package'
        manifest = safe_extract(archive, package)
        archive.unlink(missing_ok=True)
        version = manifest.get('releaseVersion')
        if version != tag:
            raise ValueError(f'The ZIP says it is {version}, the release is {tag}.')
        say(f'Extracted Venom {version}; {len(manifest.get("members", []))} files match the package manifest.')
        code = run_package_update(install, package, ['--dry-run'])
        if code != 0:
            raise ValueError(f'The new release cannot update this install (plan exit code {code}).')
        record = {'format': 1, 'tag': tag, 'package': 'package', 'zipSha256': actual,
                  'installed': install.version,
                  'stagedUtc': datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat()}
        (root / 'pending.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
    except (OSError, ValueError, zipfile.BadZipFile, urllib.error.URLError) as error:
        say(f'Preparing the update failed: {error}')
        clear_pending(install)
        write_status(args.status_file, 'error', tag, install.version, f'Preparing {tag} failed: {error}')
        return 1
    write_status(args.status_file, 'ready', tag, install.version,
                 f'Venom {tag} is ready; restart the game to install it.')
    say(f'Venom {tag} is prepared; it is installed when the game starts again.')
    return 0


def apply(install, args):
    """v0.1.16: install the prepared release (the game is closed). Exit 0 when nothing is prepared."""
    pending = pending_release(install)
    if pending is None:
        say('No prepared update.')
        return 0
    tag = pending['tag']
    if args.after_pid and not wait_for_pid(args.after_pid):
        say(f'The game (PID {args.after_pid}) did not close; the update waits for the next start.')
        return 1
    try:
        manifest = verify_package(pending['packagePath'])
        if manifest.get('releaseVersion') != tag:
            raise ValueError(f'The prepared release says it is {manifest.get("releaseVersion")}, expected {tag}.')
    except (OSError, ValueError, KeyError) as error:
        say(f'The prepared release is damaged ({error}); it is downloaded again next time.')
        clear_pending(install)
        write_status(args.status_file, 'error', tag, install.version, f'The prepared {tag} was damaged: {error}')
        return 1
    write_status(args.status_file, 'updating', tag, install.version, f'Installing Venom {tag}.')
    code = run_package_update(install, pending['packagePath'], ['--force'] if args.force else [])
    if code in (0, vm.EXIT_DIFFER):
        note = '' if code == 0 else ' Verify listed differences; run -Verify for details.'
        write_status(args.status_file, 'up_to_date', tag, tag, f'Updated to Venom {tag}.{note}')
        clear_pending(install)
    else:
        # Not retried at every start: the UPDATE GAME row prepares it again.
        clear_pending(install)
        write_status(args.status_file, 'error', tag, install.version,
                     f'The update to {tag} failed (exit code {code}); the previous version was kept.')
    return code


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('mode', choices=('check', 'update', 'stage', 'apply'))
    parser.add_argument('--install', type=Path, default=HERE,
                        help='Installed launcher folder (default: the folder of this script).')
    parser.add_argument('--api-url', default=os.environ.get('VENOM_UPDATE_API', API),
                        help='Releases API URL (default: the Venom GitHub repository).')
    parser.add_argument('--status-file', type=Path, help='Write the result in the VENOM_UPDATE_1 format.')
    parser.add_argument('--timeout', type=float, default=15)
    parser.add_argument('--after-pid', type=int, help='Wait for this game process to end first.')
    parser.add_argument('--zip', type=Path, help='Update from this local installer ZIP instead of downloading.')
    parser.add_argument('--sha256', help='Expected SHA-256 of --zip.')
    parser.add_argument('--keep-download', action='store_true', help='Keep the temporary download folder.')
    parser.add_argument('--dry-run', action='store_true', help='Download and verify, then only plan the update.')
    parser.add_argument('--force', action='store_true', help='Reinstall even when the versions are equal.')
    args = parser.parse_args(argv)
    install = vm.find_install(args.install)
    say(f'Installed: Venom {install.version} at {install.output}')

    if args.mode == 'check':
        state, release, asset, message = check(install, args.api_url, args.timeout, args.status_file)
        say(message)
        if release is not None:
            say(json.dumps({'state': state, 'latest': release['tag_name'], 'installed': install.version,
                            'prerelease': release.get('prerelease'), 'asset': asset['name'],
                            'size': asset.get('size'), 'digest': asset.get('digest'),
                            'url': asset.get('browser_download_url')}))
        return {'up_to_date': 0, 'available': EXIT_AVAILABLE, 'ready': EXIT_AVAILABLE,
                'offline': EXIT_OFFLINE}.get(state, 1)
    if args.mode == 'stage':
        return stage(install, args)
    if args.mode == 'apply':
        return apply(install, args)

    if args.after_pid and not wait_for_pid(args.after_pid):
        say(f'The game (PID {args.after_pid}) did not close; update cancelled.')
        return 1
    work = Path(tempfile.mkdtemp(prefix='venom-update-'))
    ok = False
    try:
        if args.zip:
            if not args.sha256:
                raise ValueError('--zip needs --sha256 with the expected checksum.')
            archive, actual = args.zip.resolve(), sha256(args.zip.read_bytes()).hexdigest()
            expected, tag = args.sha256.lower().removeprefix('sha256:'), None
        else:
            state, release, asset, message = check(install, args.api_url, args.timeout, args.status_file)
            say(message)
            if state == 'up_to_date' and not args.force:
                return 0
            clear_pending(install)  # v0.1.16: this full update replaces any prepared release
            if release is None:
                return EXIT_OFFLINE if state == 'offline' else 1
            tag = release['tag_name']
            published = (asset.get('digest') or '')
            if not published.startswith('sha256:'):
                raise ValueError('GitHub publishes no SHA-256 digest for this asset; not installing it.')
            expected = published.removeprefix('sha256:').lower()
            write_status(args.status_file, 'updating', tag, install.version, f'Downloading Venom {tag}.')
            archive, actual = download(asset, work, args.timeout)
        say(f'SHA-256: {actual}')
        if actual != expected:
            raise ValueError(f'Checksum mismatch: expected {expected}, downloaded {actual}. Nothing was changed.')
        say('Checksum verified.')
        package = work / 'package'
        manifest = safe_extract(archive, package)
        version = manifest.get('releaseVersion')
        if tag and version != tag:
            raise ValueError(f'The ZIP says it is {version}, the release is {tag}.')
        say(f'Extracted Venom {version}; {len(manifest.get("members", []))} files match the package manifest.')
        extra = (['--dry-run'] if args.dry_run else []) + (['--force'] if args.force else [])
        code = run_package_update(install, package, extra)
        ok = code in (0, vm.EXIT_DIFFER)  # 3: updated, but the final verify listed differences
        if ok and not args.dry_run:
            note = '' if code == 0 else ' Verify listed differences; run -Verify for details.'
            write_status(args.status_file, 'up_to_date', version, version, f'Updated to Venom {version}.{note}')
        elif not ok:
            write_status(args.status_file, 'error', version, install.version,
                         f'The update to {version} failed (exit code {code}); the previous version was kept.')
        return code
    except (OSError, ValueError, zipfile.BadZipFile, urllib.error.URLError) as error:
        say(f'Update failed: {error}')
        write_status(args.status_file, 'error', '', install.version, f'Update failed: {error}')
        return 1
    finally:
        if ok and not args.keep_download:
            shutil.rmtree(work, ignore_errors=True)
        else:
            say(f'Download folder kept: {work}')


if __name__ == '__main__':
    raise SystemExit(main())

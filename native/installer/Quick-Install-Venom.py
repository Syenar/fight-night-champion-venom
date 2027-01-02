"""Resolve owned inputs and public tools for the normal Windows installer."""
import argparse
from collections import deque
from itertools import islice
from hashlib import file_digest, sha256
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import zipfile

INSTALLER = Path(__file__).resolve().parent
NATIVE = INSTALLER.parent
PROFILE = json.loads((NATIVE / "title/title-build-profile.json").read_bytes())
DLC = json.loads((INSTALLER / "owned-dlc-manifest.json").read_bytes())
REPARSE_POINT = 1024
from save_upgrade import check_path, choose_previous
from portable_tools import cached_tool, ensure_tool
import venom_prebuilt

# Match the installed launcher's exact owned startup files before beginning a long build.
STARTUP = {
    "data/xenon/shaders/adaptfixedshader.fxo": "95975518eaaa000e6148a5a59141627a3a48631bb8b98bae5617de6cd5a41109",
    "data/xenon/fe/game/screens/createboxer/boxergrowth/boosts.big": "2a464fadcf5e4a07de5a0eba2c16892b47656bacf96856b01323023057443330",
    "datadlc/dlc_pack1/dlc/data/xenon/loc/eng/speech/speech_eng_dlc_samples.sbr": "13ee8bf8835b9f6f11d6b9a4599d094bdb4452da3002df2471574d747f276d6e",
    "datadlc/dlc_pack1/dlc/data/xenon/loc/eng/speech/speech_eng_dlc_samples.sbs": "71c9602d5982f47f2095da6de1bff276e30739a6430a1ead78066d918b172dd2",
}


def digest(path):
    with path.open("rb") as file:
        return file_digest(file, "sha256").hexdigest()


def directories(root):
    """Check a selected folder and nearby standard layouts, with a fixed search limit."""
    def list_children(path):
        try:
            for child in sorted(path.iterdir(), key=lambda entry: entry.name.casefold()):
                if (child.is_dir() and not child.is_symlink() and
                        not getattr(child.lstat(), "st_file_attributes", 0) & REPARSE_POINT):
                    yield child
        except OSError:
            return

    queue = deque([(root, 0)])
    if root.parent != Path(root.anchor):
        for name in ("TU2", "Update", "Title Update", "DLC", "Content", "45410915"):
            neighbor = root.parent / name
            if neighbor.is_dir() and not getattr(neighbor.lstat(), "st_file_attributes", 0) & REPARSE_POINT:
                queue.append((neighbor, 0))
    seen = set()
    while queue and len(seen) < 500:
        path, depth = queue.popleft()
        key = str(path).casefold()
        if key in seen:
            continue
        seen.add(key)
        yield path
        if depth < 4:
            children = (child for child in list_children(path)
                        if child.name.casefold() not in {"data", "datadlc", ".git", "venom builds"})
            queue.extend((child, depth + 1) for child in islice(children, max(0, 500 - len(queue) - len(seen))))


DLC_NAMES = {  # display names, for messages about missing packs
    "2D11497000E2F7039340F17074A4CDE6C7CF6CC745": "All Champion Mode Boxers",
    "62A114C900B115A924C864D8ADB9AD896423F66345": "Boxer Conditioning Boost - Gold",
    "49F40123DC72B607A3258F5C1B71539257B7428545": "Boxer Endurance Boost - Gold",
    "571FD652845938BD4B582C60D1CE318FD5A441B845": "Boxer Experience Point Pack - 10000 XP",
    "564D616888C8DB79B63CDD52C7A988840DF543DD45": "Boxer Experience Point Pack - 25000 XP",
    "684112ED18FD6C5CD5B7583812119EB4CDAF86D545": "Boxer Reflex Boost - Gold",
    "24E23C54F27C1DB2B06B0C8DBF22155EFA805F0445": "Boxer Speed Boost - Gold",
    "9FBC08BD770349F64521A2859FAA5CE8FF20B46545": "Boxer Strength Boost - Gold",
    "10E7B88DE8B9CD5CC0BAABDD19601BF664C7007F45": "Boxer Toughness Boost - Gold",
    "8E556554D83D410AB9D43D25F9BC9C586A7F26EC45": "Channel-Wide Presell Order",
    "E40F674A98DA244CD018C51ACA9815966328CED345": "Fight Night Legends Pack",
    "524AA398595366320990FB69B7189383DFCBB23C45": "Heavyweight Andre Bishop",
}
TITLE_ID = 0x45410915
GIB = 1 << 30


def dlc_packs():
    """{pack name: {relative path inside the pack, or '.header': SHA-256}} from the DLC manifest."""
    packs = {}
    for row in DLC:
        parts = row["Path"].replace("\\", "/").split("/")
        if parts[0] == "00000002":
            packs.setdefault(parts[1], {})["/".join(parts[2:])] = row["SHA256"].lower()
        elif parts[:2] == ["Headers", "00000002"] and parts[2].endswith(".header"):
            packs.setdefault(parts[2][:-len(".header")], {})[".header"] = row["SHA256"].lower()
    return packs


def pack_rows(pack, files):
    return {(f"Headers/00000002/{pack}.header" if name == ".header" else f"00000002/{pack}/{name}"): value
            for name, value in files.items()}


def row_pack(row):
    """The pack a DLC manifest row belongs to."""
    parts = row["Path"].replace("\\", "/").split("/")
    return parts[1] if parts[0] == "00000002" else parts[2][:-len(".header")]


def pack_name(name):
    return f"{DLC_NAMES.get(name, 'DLC')} ({name[:8]})"


class RawInputs:
    """Owned media in its original form found under the selected inputs (never modified)."""

    def __init__(self):
        self.images, self.zip_images, self.updates, self.packs, self.notes = [], [], [], {}, []
        self.seen = set()


def note_once(raw, text):
    if text not in raw.notes:
        raw.notes.append(text)


def classify_stfs(raw, package, source, member=None):
    """Remember a title update or DLC package of this title; source = (file, zip member or None)."""
    import owned_media as om
    label = source[0].name + (f" > {member}" if member else "")
    if package.title_id != TITLE_ID:
        return
    files = package.files()
    if package.content_type == om.CONTENT_TITLE_UPDATE:
        entry = files.get("default.xexp")
        if entry is None:
            note_once(raw, f"{label}: a title update package without default.xexp.")
            return
        found = sha256(package.read(entry)).hexdigest()
        if found != PROFILE["inputHashes"]["tu2Xexp"]:
            note_once(raw, f"{label}: a title update, but not TU2 (default.xexp {found[:12]}...).")
            return
        name = Path(member).name if member else source[0].name
        raw.updates.append((source, name))
    elif package.content_type == om.CONTENT_DLC:
        expected = dlc_packs()
        content = package.content_id.hex().upper()
        name = next((pack for pack in expected if pack.startswith(content)), None)
        if name is None:
            note_once(raw, f"{label}: DLC for this game that Venom does not use ({package.display_name}).")
            return
        differs = []
        for relative, value in expected[name].items():
            if relative == ".header":
                data = package.xenia_header(name)
            elif relative.casefold() in files:
                data = package.read(files[relative.casefold()])
            else:
                differs.append(relative + " (missing)")
                continue
            if sha256(data).hexdigest() != value:
                differs.append(relative)
        if differs:
            note_once(raw, f"{label}: {pack_name(name)} differs from the owned DLC: " + ", ".join(differs))
        else:
            raw.packs.setdefault(name, (source, member, package.display_name))


def scan_raw(raw, path):
    import owned_media as om
    key = str(path).casefold()
    if key in raw.seen:
        return
    raw.seen.add(key)
    try:
        if path.stat().st_size < 22 or getattr(path.lstat(), "st_file_attributes", 0) & REPARSE_POINT:
            return
    except OSError:
        return
    kind = om.sniff(path)
    try:
        if kind == "xdvdfs":
            raw.images.append(path)
        elif kind == "stfs":
            with om.StfsPackage.open(path) as package:
                classify_stfs(raw, package, (path, None))
        elif kind == "zip":
            for name, size, magic in om.zip_members(path):
                if magic[:4] in om.STFS_MAGICS and size <= om.MAX_STFS_BYTES:
                    stream, length = om.open_zip_member(path, name, om.MAX_STFS_BYTES)
                    with stream:
                        classify_stfs(raw, om.StfsPackage(stream, length, f"{path.name} > {name}"), (path, name), name)
                elif magic[:6] == om.RAR_MAGIC or magic[:6] == om.SEVENZIP_MAGIC:
                    note_once(raw, f"{path.name} holds another archive ({name}). Extract it first, for example with 7-Zip.")
                elif size >= 256 << 20 and size <= om.MAX_IMAGE_BYTES and not magic:
                    note_once(raw, f"{path.name} > {name}: cannot read this zip member (encrypted or unsupported).")
                elif size >= 256 << 20 and size <= om.MAX_IMAGE_BYTES:
                    raw.zip_images.append((path, name, size))
        elif kind in ("rar", "7z"):  # see unpack_archives
            text = ARCHIVE_NOTES.get(key, NO_7ZIP.format(path.name))
            if text:
                note_once(raw, text)
    except (om.MediaError, OSError, zipfile.BadZipFile, EOFError) as error:
        note_once(raw, f"{path.name}: cannot be read ({error}).")


ARCHIVE_NOTES = {}  # .rar/.7z path -> what to tell the player ("" = nothing)
NO_7ZIP = "{} is a .rar or .7z archive. Install 7-Zip (7-zip.org) and run setup again, or extract it yourself."


def seven_zip(tool, *arguments):
    """Run the player's own 7-Zip; never waits for a password."""
    return subprocess.run([str(tool), *map(str, arguments)], stdin=subprocess.DEVNULL, capture_output=True,
                          text=True, encoding="utf-8", errors="replace")


def archive_wanted(name, size):
    """Could this archive member be the game image, extracted game files, TU2 or a DLC package?"""
    base = re.split(r"[\\/]", name)[-1].casefold()
    return (base in ("default.xex", "default.xexp") or (base.endswith(".iso") and size >= 256 << 20) or
            base.startswith("tu_") or base.split(".")[0].upper() in dlc_packs())


def unpack_archives(roots, cache):
    """Unpack selected .rar/.7z files that hold game files into the installer cache, once, with an
    installed 7-Zip. Returns the folders to search as well. The archives are not changed."""
    import owned_media as om
    folders = {str(path).casefold(): path for root in roots if root.is_dir() for path in directories(root)}
    tool = existing("7z", Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "7-Zip/7z.exe",
                    Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / "7-Zip/7z.exe")
    found = []
    for path in candidate_files([root for root in roots if root.is_file()], list(folders.values())):
        key = str(path).casefold()
        if key in ARCHIVE_NOTES and not ARCHIVE_NOTES[key]:
            continue
        try:
            with open(path, "rb") as stream:
                head = stream.read(6)
        except OSError:
            continue
        if head not in (om.RAR_MAGIC[:6], om.SEVENZIP_MAGIC[:6]):
            continue
        part = re.search(r"\.part0*(\d+)\.rar$", path.name, re.IGNORECASE)
        if part and int(part.group(1)) != 1:
            ARCHIVE_NOTES[key] = ""  # read through part 1
            continue
        if tool is None:
            ARCHIVE_NOTES[key] = NO_7ZIP.format(path.name)
            continue
        listing = seven_zip(tool, "l", "-slt", "-ba", "-sccUTF-8", "-p-", "--", path)
        if listing.returncode != 0:
            ARCHIVE_NOTES[key] = f"{path.name}: 7-Zip cannot read it (damaged, password-protected or a missing part)."
            continue
        members = re.findall(r"^Path = (.*?)\r?$.*?^Size = (\d*)", listing.stdout, re.MULTILINE | re.DOTALL)
        members = [(name, int(size or 0)) for name, size in members]
        if not any(archive_wanted(name, size) for name, size in members):
            ARCHIVE_NOTES[key] = ""
            continue
        final = cache / ("archive-" + om.quick_identity(path)[:12])
        staging, receipt = final.with_name(final.name + ".partial"), final.with_name(final.name + ".json")
        for target in (final, staging, receipt):
            check_path(target)
        if not (final.is_dir() and read_receipt(receipt)):
            total = sum(size for _, size in members)
            check_space(cache, total + GIB, f"the files inside {path.name}")
            print(f"Unpacking {path.name} with 7-Zip ({total / GIB:.1f} GB; this can take a few minutes)...", flush=True)
            for left in (staging, final):  # an unfinished earlier try of this installer
                if left.exists():
                    shutil.rmtree(left)
            staging.mkdir(parents=True)
            result = seven_zip(tool, "x", "-y", "-bd", "-bso0", "-p-", f"-o{staging}", "--", path)
            if result.returncode != 0:
                shutil.rmtree(staging, ignore_errors=True)
                ARCHIVE_NOTES[key] = f"{path.name}: 7-Zip could not unpack it: {result.stderr.strip()[-300:]}"
                continue
            for item in staging.rglob("*"):
                if getattr(item.lstat(), "st_file_attributes", 0) & REPARSE_POINT:
                    raise ValueError(f"{path.name} holds a link ({item.name}); extract it yourself.")
            staging.rename(final)
            receipt.write_text(json.dumps({"format": 1, "source": path.name}) + "\n", encoding="utf-8")
        ARCHIVE_NOTES[key] = ""
        found.append(final)
    return found


def candidate_files(roots, folders):
    count = 0
    for root in roots:
        if root.is_file():
            count += 1
            yield root
    for folder in folders:
        try:
            children = sorted(folder.iterdir(), key=lambda entry: entry.name.casefold())
        except OSError:
            continue
        for child in children:
            if count >= 4000:
                return
            try:
                if child.is_file() and not child.is_symlink():
                    count += 1
                    yield child
            except OSError:
                continue


def progress_printer(label, total):
    state = {"done": 0, "next": 0}

    def report(amount):
        state["done"] += amount
        if state["done"] >= state["next"] or state["done"] == total:
            print(f"  {label}: {state['done'] / GIB:.2f} of {total / GIB:.2f} GB "
                  f"({100 * state['done'] // max(total, 1)}%)", flush=True)
            state["next"] = state["done"] + max(total // 20, 1)
    return report


def check_space(folder, needed, what):
    probe = folder
    while not probe.exists():
        probe = probe.parent
    free = shutil.disk_usage(probe).free
    if free < needed:
        raise ValueError(f"Not enough free space for {what} on {probe.anchor}: "
                         f"{needed / GIB:.1f} GB needed, {free / GIB:.1f} GB free.")


def read_receipt(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def tree_matches(folder, files):
    try:
        return all((folder / relative).is_file() and (folder / relative).stat().st_size == size
                   for relative, (size, _) in files.items())
    except OSError:
        return False


def finish_component(staging, final, receipt, record):
    check_path(final)
    receipt.write_text(json.dumps(record, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    staging.rename(final)


def check_game_files(lookup, label):
    """retailXex and STARTUP hashes; lookup(relative) -> sha256 or None."""
    found = lookup("default.xex")
    if found != PROFILE["inputHashes"]["retailXex"]:
        return f"{label}: default.xex is " + ("missing" if found is None else f"not the retail version ({found[:12]}...)")
    for relative, expected in STARTUP.items():
        if lookup(relative) != expected:
            return f"{label}: {relative} is missing or differs from the retail disc."
    return None


LEGENDS = "E40F674A98DA244CD018C51ACA9815966328CED345"
# The game folder holds the disc's databigs members as loose files (data/...) and the Fight Night
# Legends DLC's dlc folder under datadlc/dlc_pack1/dlc, with the two Legends speech banks and the
# bare-knuckles state machine taken out of its dlc_main.big; the launcher reads those files.
LEGENDS_LOOSE = {
    "data/xenon/loc/eng/speech/speech_eng_dlc_samples.sbr":
        ("datadlc", "dlc_pack1", "dlc", "data", "xenon", "loc", "eng", "speech", "speech_eng_dlc_samples.sbr"),
    "data/xenon/loc/eng/speech/speech_eng_dlc_samples.sbs":
        ("datadlc", "dlc_pack1", "dlc", "data", "xenon", "loc", "eng", "speech", "speech_eng_dlc_samples.sbs"),
    "data/common/statemachine/bareknuckles.xml": ("datadlc", "dlc_pack1", "dlc", "data", "xenon", "bareknuckles.xml"),
}


DERIVED_FILES = INSTALLER / "game-derived-files.json"


def add_derived_files(game, extracted):
    """Loose files the native build reads under names the disc does not use (Legends character files and
    dlc_main.big members where the runtime opens them, shader aliases, store images): byte copies of
    members or files already extracted, each checked against its pinned SHA-256."""
    import owned_media as om
    if not DERIVED_FILES.is_file():
        return 0
    entries = json.loads(DERIVED_FILES.read_bytes())["files"]
    present = {key.casefold() for key in extracted}

    def write(entry, data):
        if hashlib.sha256(data).hexdigest() != entry["sha256"]:
            raise ValueError(f"Derived game file differs from the pinned bytes: {entry['target']}")
        parts = tuple(entry["target"].split("/"))
        if entry["target"].casefold() in present:
            raise ValueError(f"Derived game file would replace an extracted file: {entry['target']}")
        target = om.safe_target(game, parts)
        extracted[entry["target"]] = (len(data), om._write_stream(iter([data]), target, len(data)))
    archives = {}
    for entry in entries:
        if "archive" in entry:
            archives.setdefault(entry["archive"], []).append(entry)
        else:
            write(entry, (game / entry["copy"]).read_bytes())
    for archive, items in sorted(archives.items()):
        path = game / archive
        index = {"/".join(parts): (offset, length) for parts, offset, length in om.big_entries(path)}
        with open(path, "rb") as stream:
            for entry in items:
                offset, length = index[entry["member"]]
                stream.seek(offset)
                write(entry, stream.read(length))
    return len(entries)


def unpack_game_data(staging, dlc_root, extracted, progress):
    """Loose data: every databigs/**/*.big member, then datadlc/dlc_pack1 from the Legends DLC."""
    import owned_media as om
    refuse = {key.casefold() for key in extracted}
    for big in sorted((staging / "databigs").rglob("*.big"), key=lambda p: p.as_posix().casefold()):
        added = om.extract_big(big, staging, progress, refuse)
        refuse |= {key.casefold() for key in added}
        extracted.update(added)
    legends = dlc_root / "00000002" / LEGENDS / "dlc"
    for source in sorted(legends.rglob("*")):
        if source.is_file():
            parts = ("datadlc", "dlc_pack1", "dlc", *source.relative_to(legends).parts)
            target = om.safe_target(staging, parts)
            with open(source, "rb") as stream:
                size = source.stat().st_size
                extracted["/".join(parts)] = (size, om._write_stream(iter(lambda: stream.read(om.CHUNK), b""), target, size))
    added = om.extract_big(legends / "data/xenon/dlc_main.big", staging, None, refuse, LEGENDS_LOOSE)
    if len(added) != len(LEGENDS_LOOSE):
        raise ValueError("The Fight Night Legends DLC lacks its speech or bare-knuckles files.")
    extracted.update(added)
    add_derived_files(staging, extracted)


def extract_game(raw, base, dlc_root):
    """Extract a verified retail image into base/game (reused when already complete)."""
    import owned_media as om
    final, staging, receipt = base / "game", base / "game.partial", base / "game.json"
    record = read_receipt(receipt)
    if final.is_dir() and record and tree_matches(final, record.get("files", {})):
        problem = check_game_files(lambda rel: digest(final / rel) if (final / rel).is_file() else None,
                                   "Cached game")
        if problem is None:
            print(f"Reusing the verified game files extracted earlier ({final}).", flush=True)
            return final
    if final.exists():
        raise ValueError(f"A previous extraction is incomplete or changed: {final}. "
                         "Move that folder away and run setup again.")
    problems = []
    for item in [*raw.images, *raw.zip_images]:
        spool = None
        try:
            if isinstance(item, tuple):
                archive, member, size = item
                spool = base / "zip-image.partial"
                check_space(base, size + GIB, f"the game image inside {archive.name}")
                print(f"Unpacking {member} from {archive.name} (this takes a few minutes)...", flush=True)
                stream, _ = om.open_zip_member(archive, member, om.MAX_IMAGE_BYTES, spool)
                stream.close()
                path, label = next(spool.iterdir()), f"{archive.name} > {member}"
            else:
                path, label = item, item.name
            with om.XdvdfsImage(path) as image:
                entries = list(image.walk())
                files = {"/".join(parts).casefold(): (sector, size) for parts, sector, size in entries}
                xex = files.get("default.xex")
                found = image.file_sha256(*xex) if xex else None
                if found != PROFILE["inputHashes"]["retailXex"]:
                    problems.append(f"{label}: default.xex is " +
                                    ("missing" if found is None else f"not the retail version ({found[:12]}...)"))
                    continue
                total = sum(size for _, _, size in entries)
                bigs = sum(size for parts, _, size in entries if parts[0].casefold() == "databigs")
                existing = sum(p.stat().st_size for p in staging.rglob("*") if p.is_file()) if staging.is_dir() else 0
                check_space(base, max(total + bigs - existing, 0) + GIB, "the extracted game files")
                print(f"Extracting the game from {label}: {len(entries)} files, {total / GIB:.1f} GB, then "
                      f"its data archives (about {bigs / GIB:.1f} GB more; this takes a few minutes)...", flush=True)
                check_path(staging)
                report = progress_printer("game files", total + bigs)
                extracted = image.extract(staging, report, entries)
            unpack_game_data(staging, dlc_root, extracted, report)
            problem = check_game_files(
                lambda rel: next((value for key, (_, value) in extracted.items() if key.casefold() == rel.casefold()), None),
                "Extracted game")
            if problem:
                raise ValueError(problem)
            finish_component(staging, final, receipt, {"format": 1, "source": label, "files": extracted})
            print(f"Game files extracted and verified ({len(extracted)} files).", flush=True)
            return final
        finally:
            if spool is not None and spool.is_dir():
                shutil.rmtree(spool, ignore_errors=True)  # installer-owned temporary copy only
    raise ValueError(("No usable game image: " + "; ".join(problems)) if problems else "No game image found.")


def open_package(source, member):
    import owned_media as om
    path = source[0]
    if member:
        stream, length = om.open_zip_member(path, member, om.MAX_STFS_BYTES)
        return om.StfsPackage(stream, length, f"{path.name} > {member}")
    return om.StfsPackage.open(path)


def extract_update(raw, base):
    """The TU2 package's files into base/update (default.xexp feeds the build)."""
    final, staging, receipt = base / "update", base / "update.partial", base / "update.json"
    record = read_receipt(receipt)
    if (final.is_dir() and record and tree_matches(final, record.get("files", {})) and
            (final / "default.xexp").is_file() and digest(final / "default.xexp") == PROFILE["inputHashes"]["tu2Xexp"]):
        return final
    if final.exists():
        raise ValueError(f"A previous extraction is incomplete or changed: {final}. Move it away and retry.")
    (source, name) = raw.updates[0]
    print(f"Extracting the title update from {name}...", flush=True)
    check_path(staging)
    with open_package(source, source[1]) as package:
        extracted = package.extract(staging)
    if digest(staging / "default.xexp") != PROFILE["inputHashes"]["tu2Xexp"]:
        raise ValueError("The extracted title update differs from TU2.")
    finish_component(staging, final, receipt, {"format": 1, "source": name, "files": extracted})
    return final


def build_dlc(raw, base, extracted_packs, need_update_layout):
    """base/dlc: the Xenia content folder for title 45410915. DLC in the extracted form the build
    imports (00000002/<pack>/... plus Headers/00000002/<pack>.header, the 332-byte Xenia content
    record), and the title update as Xenia's Install Content leaves it (000B0000/<package>)."""
    import owned_media as om
    final, staging, receipt = base / "dlc", base / "dlc.partial", base / "dlc.json"
    record = read_receipt(receipt)
    rows = {row["Path"]: row["SHA256"].lower() for row in DLC
            if row_pack(row) in raw.packs or row_pack(row) in extracted_packs}
    if final.is_dir() and record and tree_matches(final, record.get("files", {})) and all(
            (final / path).is_file() and digest(final / path) == value for path, value in rows.items()):
        return final
    if final.exists():
        raise ValueError(f"A previous extraction is incomplete or changed: {final}. Move it away and retry.")
    print("Preparing the owned DLC (and title update) in the Xenia content layout...", flush=True)
    check_path(staging)
    files = {}
    for pack, entry in dlc_packs().items():
        if pack in raw.packs:
            (source, member, _) = raw.packs[pack]
            with open_package(source, member) as package:
                for relative, value in package.extract(staging / "00000002" / pack).items():
                    files[f"00000002/{pack}/{relative}"] = value
                header = package.xenia_header(pack)
            target = om.safe_target(staging, ("Headers", "00000002", pack + ".header"))
            files[f"Headers/00000002/{pack}.header"] = (len(header), om._write_stream(iter([header]), target, len(header)))
        elif pack in extracted_packs:
            folder = extracted_packs[pack]
            for relative in pack_rows(pack, entry):
                target = om.safe_target(staging, tuple(relative.split("/")))
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(folder / relative, target)
                files[relative] = (target.stat().st_size, digest(target))
    if need_update_layout:
        # Xenia's Install Content copies a read-only STFS package (every retail title update)
        # unchanged to 000B0000/<package file name> and writes no header for it
        # (ContentManager::InstallContentPackage); the game mounts the package from there.
        (source, name) = raw.updates[0]
        safe = om.safe_component(name)
        target = om.safe_target(staging, ("000B0000", safe))
        if source[1]:
            stream, length = om.open_zip_member(source[0], source[1], om.MAX_STFS_BYTES)
            with stream:
                value = om._write_stream(iter(lambda: stream.read(om.CHUNK), b""), target, length)
        else:
            length = source[0].stat().st_size
            with open(source[0], "rb") as stream:
                value = om._write_stream(iter(lambda: stream.read(om.CHUNK), b""), target, length)
        files[f"000B0000/{safe}"] = (length, value)
    differs = [path for path, value in rows.items() if files.get(path, (0, None))[1] != value]
    if differs:
        raise ValueError("The prepared DLC differs from the owned DLC manifest: " + ", ".join(differs))
    finish_component(staging, final, receipt, {"format": 1, "files": files})
    print(f"DLC prepared and verified ({len(rows)} files).", flush=True)
    return final


# The game runtime opens loose game files with classic Windows paths (at most 259 characters). The
# deepest file of the game folder is this long below the game root:
# data\xenon\fe\external\ion_sports07\components\commonartcomponents\lib\spreadsheet_columnhighlight.big
LONGEST_GAME_FILE = 102
MAX_RUNTIME_PATH = 259


def check_game_root_length(game):
    longest = len(str(game)) + 1 + LONGEST_GAME_FILE
    if longest > MAX_RUNTIME_PATH:
        raise ValueError(f"The game files would be too deep for the game ({longest} characters; Windows allows "
                         f"{MAX_RUNTIME_PATH}): {game}\nMove the installer folder to a shorter path, for example "
                         "D:\\Venom, and run it again.")


def media(roots, cache=None, extract=True):
    """Find the verified retail game, TU2 and owned DLC under the selected files and folders.

    Extracted folders are used where they are. Otherwise the original media is read (a disc
    image, the TU2 package, DLC packages, raw or in zip files; detected by content, not by name)
    and extracted once into cache/extracted-<id>, then verified against the same hashes."""
    roots = [roots] if isinstance(roots, Path) else list(roots)
    if cache is not None:
        roots += unpack_archives(roots, cache)
    hashes = PROFILE["inputHashes"]
    folders, seen = [], set()
    for root in roots:
        if root.is_dir():
            for path in directories(root):
                if str(path).casefold() not in seen:
                    seen.add(str(path).casefold())
                    folders.append(path)
    retail, update, dlc = [], [], []
    packs = dlc_packs()
    extracted_packs, pack_notes = {}, []
    for path in folders:
        if (path / "default.xex").is_file() and digest(path / "default.xex") == hashes["retailXex"]:
            retail.append(path)
        if (path / "default.xexp").is_file() and digest(path / "default.xexp") == hashes["tu2Xexp"]:
            update.append(path)
        if (path / "00000002").is_dir():
            whole = True
            for pack, entry in packs.items():
                differs = [relative for relative, value in pack_rows(pack, entry).items()
                           if not (path / relative).is_file() or digest(path / relative) != value]
                if not differs:
                    extracted_packs.setdefault(pack, path)
                else:
                    whole = False
                    if (path / "00000002" / pack).is_dir():
                        pack_notes.append(f"{path}: {pack_name(pack)} differs: " + ", ".join(differs))
            if whole:
                dlc.append(path)
    # Identical retail code can accompany different extracted data; defer that choice.
    if any(root in retail for root in roots):
        game = next(root for root in roots if root in retail)
    elif len(retail) == 1:
        game = retail[0]
    elif len(retail) > 1:
        raise ValueError("Multiple retail folders match. Select the extracted retail game folder directly.")
    else:
        game = None
    if game is not None:
        for relative, expected in STARTUP.items():
            path = game / relative
            if not path.is_file() or digest(path) != expected:
                raise ValueError(f"The extracted retail game is missing the verified file {relative}.")
    update = next((path for path in update if path != game), update[0]) if update else None
    dlc = dlc[0] if dlc else None
    if game is not None and update is not None and dlc is not None:
        print_checklist(True, True, [])
        check_game_root_length(game)
        sibling = game / "default.xexp"
        if sibling.exists() and (not sibling.is_file() or digest(sibling) != hashes["tu2Xexp"]):
            raise ValueError("The update beside default.xex differs from the required title update.")
        return game, update, dlc
    # Something is missing in extracted form: look at the original media.
    raw = RawInputs()
    print("Looking for your original game image, TU2 and DLC files...", flush=True)
    for path in candidate_files(roots, folders):
        scan_raw(raw, path)
    missing_packs = [pack for pack in packs if pack not in extracted_packs and pack not in raw.packs]
    print_checklist(game is not None or bool(raw.images or raw.zip_images), update is not None or bool(raw.updates),
                    missing_packs)
    problems = []
    if game is None and not raw.images and not raw.zip_images:
        problems.append("retail game: no extracted default.xex and no Xbox 360 game image (.iso) found")
    if update is None and not raw.updates:
        problems.append("TU2 update: no default.xexp and no TU2 package (TU_12K228L_000000C000000.00000000000G3) found")
    # Venom's Settings menu and speech are made from the Legends Pack; the other packs are optional.
    if LEGENDS in missing_packs:
        problems.append("owned DLC: missing or different: " + pack_name(LEGENDS))
    if problems:
        raise ValueError("Could not find verified " + "; ".join(problems) + "." +
                         "".join("\n  " + text for text in pack_notes + raw.notes) +
                         "\nPut your game ISO, the TU2 file and your DLC files (or zips) in one folder and "
                         "select it, or drop them onto the installer.")
    if missing_packs:
        print("Installing without these optional DLC packs (missing or different): " +
              ", ".join(pack_name(pack) for pack in missing_packs) +
              ". Online fights need the same DLC on both PCs.", flush=True)
    if cache is None:
        raise ValueError("Original game files were found but need extracting; choose an installation output.")
    # The cache also gets the complete Xenia content layout of the title update whenever the TU2
    # package is among the inputs, so the DLC folder is rebuilt there in that case too.
    rebuild_dlc = dlc is None or bool(raw.updates)
    sources = []
    if game is None:
        sources += [("image", quick_source(item)) for item in raw.images + raw.zip_images]
    if raw.updates:
        sources += [("update", quick_source(source[0]), source[1] or "", name) for source, name in raw.updates[:1]]
    if rebuild_dlc:
        sources += sorted(("dlc", pack, quick_source(source[0]), member or "")
                          for pack, (source, member, _) in raw.packs.items() if pack in missing_packs)
        sources += sorted(("dlc-folder", pack) for pack in packs if pack not in missing_packs and pack not in raw.packs)
    if missing_packs:
        sources.append(("dlc-without", sorted(missing_packs)))
    base = cache / ("extracted-" + sha256(json.dumps(sources).encode()).hexdigest()[:12])
    check_path(base)
    check_game_root_length(game or base / "game")
    if not extract:
        return (game or base / "game", update or base / "update", dlc or base / "dlc")
    base.mkdir(parents=True, exist_ok=True)
    if update is None:
        update = extract_update(raw, base)
    if rebuild_dlc:
        dlc = build_dlc(raw, base, {pack: extracted_packs[pack] for pack in extracted_packs if pack not in raw.packs},
                        bool(raw.updates))
    if game is None:
        game = extract_game(raw, base, dlc)
    for path in (game, update, dlc):
        check_path(path)
    for relative, expected in STARTUP.items():
        if digest(game / relative) != expected:
            raise ValueError(f"The extracted retail game is missing the verified file {relative}.")
    return game, update, dlc


def print_checklist(game, update, missing_packs):
    """One machine-readable line the Windows installer shows as its file checklist."""
    total = len(dlc_packs())
    print("CHECKLIST " + json.dumps({"game": bool(game), "tu2": bool(update), "dlc": total - len(missing_packs),
                                     "dlcTotal": total,
                                     "missing": [DLC_NAMES.get(pack, pack) for pack in missing_packs]}), flush=True)


def quick_source(item):
    import owned_media as om
    if isinstance(item, tuple):
        return [om.quick_identity(item[0]), item[1]]
    return om.quick_identity(item)


def existing(command, *locations):
    for name in (*locations, shutil.which(command)):
        if name:
            path = Path(name)
            if path.is_absolute() and path.is_file() and not getattr(path.lstat(), "st_file_attributes", 0) & REPARSE_POINT:
                return path
    return None


def powershell_tool(cache, check_only):
    """PowerShell 7 for the launcher scripts: installed, cached, or downloaded from its official release."""
    found = cached_tool("powershell", cache) or existing(
        "pwsh", Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "PowerShell/7/pwsh.exe")
    if found is None and not check_only:
        found = ensure_tool("powershell", cache)
    return found


def prebuilt_folder():
    path = venom_prebuilt.folder(NATIVE)
    if path is None:
        raise ValueError("This is the source-only download. Download the Windows installer ZIP of this release.")
    return path


def maintenance(mode, install, output, dry_run=False):
    """v0.1.9: verify / repair / update an existing install with this release."""
    import venom_maintenance as vm
    argv = [mode, "--install", str(install), "--package", str(NATIVE)]
    if dry_run:
        argv.append("--dry-run")
    print(f"Venom {mode}: {install}", flush=True)
    code = vm.main(argv)
    if output is not None and not dry_run:
        # The Windows installer checks this record (instead of a new build receipt) after an
        # in-place update, verify or repair of an existing install.
        record = output.parent / ".venom-maintenance" / (output.name + ".json")
        record.parent.mkdir(parents=True, exist_ok=True)
        record.write_text(json.dumps({"format": 1, "mode": mode, "install": str(install),
                                      "exitCode": code, "package": str(NATIVE)}, indent=2) + "\n",
                          encoding="utf-8")
    return code


def existing_install(builds):
    """The single active Venom install in a builds folder (None if there is none)."""
    import venom_maintenance as vm
    if not builds.is_dir():
        return None
    installs = vm.discover_installs(builds)
    if len(installs) > 1:
        listing = "\n".join(f"  {item.output} ({item.version})" for item in installs)
        raise ValueError("Several Venom installs are in this builds folder. Update one with --install, "
                         "or build a new one with --side-by-side:\n" + listing)
    return installs[0] if installs else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-folder", type=Path, action="append",
                        help="A folder or file holding your owned media (repeat for several: game image, "
                             "TU2 package, DLC packages or zips, or extracted folders).")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--check", action="store_true", help="Resolve inputs without preparing an install.")
    # v0.1.9 maintenance of an existing installation (see venom_maintenance.py).
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--verify", action="store_true", help="Check every release file of --install.")
    group.add_argument("--repair", action="store_true", help="Verify --install and restore/rebuild what differs.")
    group.add_argument("--update", action="store_true", help="Update --install in place to this release.")
    parser.add_argument("--install", type=Path, help="Existing install (launcher folder, output or builds folder).")
    parser.add_argument("--dry-run", action="store_true", help="With --update/--repair: plan only.")
    parser.add_argument("--side-by-side", action="store_true",
                        help="Build a new install next to an existing one instead of updating it in place.")
    args = parser.parse_args()
    mode = "verify" if args.verify else "repair" if args.repair else "update" if args.update else None
    if mode:
        target = args.install or (args.output.parent if args.output else None)
        if target is None:
            raise ValueError("Select the existing installation with --install.")
        return maintenance(mode, target.resolve(), args.output.resolve() if args.output else None, args.dry_run)
    if not args.game_folder or args.output is None:
        raise ValueError("Select your game files (folder, ISO, TU2 and DLC) and an installation output.")
    roots = []
    for item in args.game_folder:
        try:
            resolved = item.resolve(strict=True)
        except OSError:
            raise ValueError(f"Not found: {item}") from None
        if resolved not in roots:
            roots.append(resolved)
    output = args.output.resolve()
    if not args.side_by_side and not args.check and not output.exists():
        # Running the newest installer on a builds folder that already holds a Venom install
        # updates that install in place (same version: verify, and repair what differs).
        current = existing_install(output.parent)
        import venom_maintenance as vm
        new = vm.package_version(NATIVE)
        if current is not None and vm.is_private_test(new) and current.version != new:
            # v0.1.12-online-test: a private test build never replaces another install; it builds beside it.
            print(f"Found Venom {current.version} in {current.output}. This private test build "
                  f"({new}) is installed beside it; that install is not changed.", flush=True)
            current = None
        if current is not None:
            same = vm.version_key(current.version) == vm.version_key(new) and new is not None
            print(f"Found Venom {current.version} in {current.output}.", flush=True)
            print("Updating it in place; saves and settings are kept." if not same else
                  "It is this release; checking its files.", flush=True)
            return maintenance("repair" if same else "update", current.launcher, output)
    cache = output.parent / ".venom-inputs"
    if output.exists() or not all(root.is_dir() or root.is_file() for root in roots):
        raise ValueError("Select your game files and a fresh installation output.")
    check_path(args.output.absolute())
    check_path(cache)

    def separate(paths):
        for path in paths:
            check_path(path)
            if any(target.is_relative_to(path) or path.is_relative_to(target) for target in (output, cache)):
                raise ValueError("The installation output and cache must be separate from game files and this package.")
    separate((*roots, INSTALLER.parent.parent))
    print("Checking your game files...", flush=True)
    media(roots, cache, extract=False)  # fast: finds and checks the inputs, prints the checklist
    prebuilt = prebuilt_folder()
    if not args.check:
        venom_prebuilt.ensure_runtime(prebuilt, output.parent / "logs",
                                      os.environ.get("VENOM_NO_DIALOGS") != "1",
                                      lambda text: print(text, flush=True))
    game, update, dlc = media(roots, cache, extract=not args.check)
    # Folders extracted by this installer live in its own cache; everything else must stay separate.
    separate(path for path in (game, update, dlc) if not path.is_relative_to(cache))
    if output.parent.is_dir():
        choose_previous(output, None)
    print("Found verified game, TU2 and owned DLC.", flush=True)
    powershell = powershell_tool(cache, args.check)
    if args.check:
        print(json.dumps({"game": str(game), "update": str(update), "dlc": str(dlc),
                          "missingRuntime": venom_prebuilt.missing_runtime(),
                          "requiresUpdateStaging": game == update}))
        return 0
    if update == game:
        update = cache / ("tu2-" + PROFILE["inputHashes"]["tu2Xexp"][:12])
        final = update / "default.xexp"
        check_path(final)
        update.mkdir(parents=True, exist_ok=True)
        if not final.exists():
            with TemporaryDirectory(dir=update, prefix="tu2-copy-") as temporary:
                copied = Path(temporary) / final.name
                shutil.copy2(game / final.name, copied)
                if digest(copied) != PROFILE["inputHashes"]["tu2Xexp"]:
                    raise ValueError("The owned title update changed while it was copied.")
                try:
                    copied.rename(final)
                except FileExistsError:
                    pass
        check_path(final)
        if digest(final) != PROFILE["inputHashes"]["tu2Xexp"]:
            raise ValueError("A staged title update does not match the owned input.")
    # The embeddable runtime does not add the script directory to sys.path.
    entry = ("import runpy,sys; from pathlib import Path; script=sys.argv.pop(1); "
             "sys.argv[0]=script; sys.path.insert(0,str(Path(script).parent)); "
             "runpy.run_path(script,run_name='__main__')")
    cmd = [sys.executable, "-u", "-B", "-c", entry, str(INSTALLER / "Build-Install-Venom.py")]
    for name, value in {
        "game-data-root": game, "update-data-root": update,
        "dlc-title-root": dlc, "output": output,  # v0.1.17: --jobs is automatic
        "powershell": powershell,
    }.items():
        cmd.extend(("--" + name, str(value)))
    return subprocess.run(cmd, check=False).returncode


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"Setup needs attention: {error}", file=sys.stderr)
        raise SystemExit(1)

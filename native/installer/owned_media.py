"""Read-only readers for owned Xbox 360 media: XDVDFS game images (XISO / full disc ISO),
STFS packages (LIVE / CON / PIRS: title updates and DLC) and zip archives holding them.

Standard library only. Inputs are opened read only and never written, renamed or moved; output
goes only below a destination folder chosen by the caller. Large images are streamed in
fixed-size chunks. Every name taken from media is checked before it becomes a path, and sizes,
entry counts and directory depth are bounded.
"""
from hashlib import sha1, sha256
import io
import os
from pathlib import Path
import stat
import struct
import zipfile

SECTOR = 2048
CHUNK = 1 << 20
XDVDFS_MAGIC = b"MICROSOFT*XBOX*MEDIA"
# Game partition offsets: plain XISO, XGD2 (Xbox 360 DVD-9 full image), XGD3, XGD1.
XDVDFS_OFFSETS = (0, 0xFD90000, 0x2080000, 0x18300000)
STFS_MAGICS = (b"LIVE", b"CON ", b"PIRS")
RAR_MAGIC = b"Rar!\x1a\x07"
SEVENZIP_MAGIC = b"7z\xbc\xaf\x27\x1c"
ZIP_MAGICS = (b"PK\x03\x04", b"PK\x05\x06")
CONTENT_DLC = 0x00000002
CONTENT_TITLE_UPDATE = 0x000B0000
MAX_IMAGE_BYTES = 10 << 30          # largest Xbox 360 disc image (XGD3 ~8.5 GB) plus margin
MAX_FILE_BYTES = (4 << 30) - 1      # XDVDFS and STFS sizes are 32-bit
MAX_STFS_BYTES = 4 << 30
MAX_ENTRIES = 200_000
MAX_DEPTH = 32
MAX_DIRECTORY_BYTES = 64 << 20
MAX_ZIP_MEMBERS = 4096
MAX_TOTAL_BYTES = 10 << 30          # all files extracted from one image
_RESERVED = {"CON", "PRN", "AUX", "NUL", *(f"COM{i}" for i in range(10)), *(f"LPT{i}" for i in range(10))}
_BAD_CHARACTERS = set('<>:"/\\|?*')


class MediaError(ValueError):
    """The media is not a supported, well-formed image or package."""


def safe_component(name):
    """A single file or folder name from media, refused if it could escape or misbehave on Windows."""
    if (not name or name in (".", "..") or len(name) > 255 or name != name.strip() or name.endswith(".")
            or any(ord(c) < 32 or c in _BAD_CHARACTERS for c in name)
            or name.split(".")[0].upper() in _RESERVED):
        raise MediaError(f"Unsafe name in media: {name!r}")
    return name


def _redirected(path):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    return stat.S_ISLNK(info.st_mode) or bool(getattr(info, "st_file_attributes", 0) & 1024)


def safe_target(destination, parts):
    """destination/parts..., refused unless it stays inside destination without redirections."""
    if not parts or len(parts) > MAX_DEPTH:
        raise MediaError("Media path is empty or too deep.")
    root = Path(destination).resolve()
    target = root.joinpath(*(safe_component(part) for part in parts))
    if not target.resolve().is_relative_to(root):
        raise MediaError(f"Media path leaves the destination: {'/'.join(parts)}")
    cursor = target
    while cursor != root:
        if _redirected(cursor):
            raise MediaError(f"Destination path is redirected: {cursor}")
        cursor = cursor.parent
    return target


def _write_stream(chunks, target, size, progress=None):
    """Write chunks to target (replacing it), check the length, and return the SHA-256."""
    target.parent.mkdir(parents=True, exist_ok=True)
    if _redirected(target):
        raise MediaError(f"Destination file is redirected: {target}")
    hasher, written = sha256(), 0
    with open(target, "wb") as output:
        for chunk in chunks:
            written += len(chunk)
            if written > size:
                raise MediaError(f"Media file is longer than its directory entry: {target.name}")
            hasher.update(chunk)
            output.write(chunk)
            if progress:
                progress(len(chunk))
    if written != size:
        raise MediaError(f"Media file is shorter than its directory entry: {target.name}")
    return hasher.hexdigest()


def _read_exact(stream, offset, size):
    stream.seek(offset)
    data = stream.read(size)
    if len(data) != size:
        raise MediaError("Media is truncated.")
    return data


# ---------------------------------------------------------------------------------- XDVDFS
class XdvdfsImage:
    """An Xbox game image: XDVDFS volume at one of the standard partition offsets."""

    def __init__(self, path):
        self.path = Path(path)
        self.stream = open(self.path, "rb")
        try:
            self.size = os.fstat(self.stream.fileno()).st_size
            if self.size > MAX_IMAGE_BYTES:
                raise MediaError(f"{self.path.name} is larger than any Xbox 360 disc image.")
            self.base = None
            for offset in XDVDFS_OFFSETS:
                if offset + 33 * SECTOR > self.size:
                    continue
                volume = _read_exact(self.stream, offset + 32 * SECTOR, SECTOR)
                if volume[:20] == XDVDFS_MAGIC and volume[0x7EC:0x800] == XDVDFS_MAGIC:
                    self.base = offset
                    self.root_sector, self.root_size = struct.unpack_from("<II", volume, 20)
                    break
            if self.base is None:
                raise MediaError(f"{self.path.name} is not an Xbox game image (no XDVDFS volume).")
        except BaseException:
            self.stream.close()
            raise

    def close(self):
        self.stream.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    @staticmethod
    def probe(path):
        """True when path holds an XDVDFS volume (reads at most four sectors)."""
        try:
            with open(path, "rb") as stream:
                size = os.fstat(stream.fileno()).st_size
                for offset in XDVDFS_OFFSETS:
                    if offset + 33 * SECTOR <= size:
                        stream.seek(offset + 32 * SECTOR)
                        if stream.read(20) == XDVDFS_MAGIC:
                            return True
        except OSError:
            pass
        return False

    def _span(self, sector, size):
        start = self.base + sector * SECTOR
        if size < 0 or start + size > self.size:
            raise MediaError(f"{self.path.name}: an entry points outside the image.")
        return start

    def _directory(self, sector, size):
        if size == 0:
            return []
        if size > MAX_DIRECTORY_BYTES:
            raise MediaError(f"{self.path.name}: directory table too large.")
        data = _read_exact(self.stream, self._span(sector, size), size)
        entries, pending, seen = [], [0], set()
        while pending:
            offset = pending.pop()
            if offset in seen:
                continue
            seen.add(offset)
            if offset + 14 > len(data):
                raise MediaError(f"{self.path.name}: corrupt directory table.")
            left, right, start, length, attributes, name_length = struct.unpack_from("<HHIIBB", data, offset)
            if left == 0xFFFF and right == 0xFFFF and start == 0xFFFFFFFF:
                continue  # sector padding
            if offset + 14 + name_length > len(data) or name_length == 0:
                raise MediaError(f"{self.path.name}: corrupt directory entry.")
            name = data[offset + 14:offset + 14 + name_length].decode("latin-1")
            entries.append((name, start, length, bool(attributes & 0x10)))
            for link in (left, right):
                if link and link != 0xFFFF:
                    pending.append(link * 4)
            if len(entries) > MAX_ENTRIES:
                raise MediaError(f"{self.path.name}: too many directory entries.")
        return sorted(entries, key=lambda entry: entry[0].casefold())

    def walk(self):
        """Yield (parts, sector, size) for every file, depth first, bounded."""
        pending, count, folders = [((), self.root_sector, self.root_size)], 0, set()
        while pending:
            parts, sector, size = pending.pop()
            if (sector, size) in folders:
                raise MediaError(f"{self.path.name}: directory loop.")
            folders.add((sector, size))
            subfolders = []
            for name, start, length, is_folder in self._directory(sector, size):
                path = parts + (safe_component(name),)
                count += 1
                if count > MAX_ENTRIES or len(path) > MAX_DEPTH:
                    raise MediaError(f"{self.path.name}: too many entries or too deep.")
                if is_folder:
                    subfolders.append((path, start, length))
                else:
                    if length > MAX_FILE_BYTES:
                        raise MediaError(f"{self.path.name}: file too large: {'/'.join(path)}")
                    self._span(start, length)
                    yield path, start, length
            pending.extend(reversed(subfolders))

    def files(self):
        """{casefolded posix path: (parts, sector, size)}"""
        return {"/".join(parts).casefold(): (parts, sector, size) for parts, sector, size in self.walk()}

    def chunks(self, sector, size):
        position, remaining = self._span(sector, size), size
        while remaining:
            data = _read_exact(self.stream, position, min(CHUNK, remaining))
            position += len(data)
            remaining -= len(data)
            yield data

    def file_sha256(self, sector, size):
        hasher = sha256()
        for chunk in self.chunks(sector, size):
            hasher.update(chunk)
        return hasher.hexdigest()

    def extract(self, destination, progress=None, entries=None):
        """Extract every file below destination; returns {posix path: (size, sha256)}."""
        entries = list(self.walk()) if entries is None else entries
        if sum(size for _, _, size in entries) > MAX_TOTAL_BYTES:
            raise MediaError(f"{self.path.name}: image content is larger than any Xbox 360 game.")
        result = {}
        for parts, sector, size in entries:
            target = safe_target(destination, parts)
            result["/".join(parts)] = (size, _write_stream(self.chunks(sector, size), target, size, progress))
        return result


# ------------------------------------------------------------------------------------ STFS
def _u24le(data, offset):
    return data[offset] | data[offset + 1] << 8 | data[offset + 2] << 16


def _u24be(data, offset):
    return data[offset] << 16 | data[offset + 1] << 8 | data[offset + 2]


class StfsPackage:
    """An STFS package (LIVE, CON or PIRS) read from a seekable binary stream.

    Male packages (block separation bit 0 clear) keep two copies of every hash table; the active
    copy is chosen from the volume descriptor (top table) and the parent table's status bits.
    Files are read either as consecutive blocks or by following the level-0 hash chain. Every data
    block is checked against the SHA-1 in its hash entry.
    """

    def __init__(self, stream, size, label="package"):
        self.stream, self.size, self.label = stream, size, label
        if size < 0xA000 or size > MAX_STFS_BYTES:
            raise MediaError(f"{label}: not an STFS package (size).")
        head = _read_exact(stream, 0, 0x971A)
        self.magic = head[:4]
        if self.magic not in STFS_MAGICS:
            raise MediaError(f"{label}: not an STFS package.")
        self.header_size, self.content_type = struct.unpack_from(">II", head, 0x340)
        self.title_id = struct.unpack_from(">I", head, 0x360)[0]
        self.content_id = head[0x32C:0x340]
        descriptor_size = head[0x379]
        if descriptor_size != 0x24 or struct.unpack_from(">I", head, 0x3A9)[0] != 0:
            raise MediaError(f"{label}: unsupported package volume (not STFS).")
        self.separation = head[0x37B]
        self.table_blocks = struct.unpack_from("<H", head, 0x37C)[0]
        self.table_start = _u24le(head, 0x37E)
        self.allocated = struct.unpack_from(">I", head, 0x395)[0]
        self.licenses = [struct.unpack_from(">QII", head, 0x22C + i * 0x10) for i in range(0x10)]
        self.display_name = head[0x411:0x511].decode("utf-16-be", "replace").split("\0")[0]
        self.shift = (~self.separation) & 1           # 1: male, two hash tables per level
        self.step = (0xAB, 0x718F) if self.shift == 0 else (0xAC, 0x723A)
        self.base = (self.header_size + 0xFFF) & ~0xFFF
        if self.header_size < 0x971A or self.base >= size or self.allocated > (size >> 12) + 1:
            raise MediaError(f"{label}: corrupt package header.")
        self.top_level = 0 if self.allocated <= 0xAA else 1 if self.allocated <= 0x70E4 else 2
        top_block = (0, self.step[0], self.step[1])[self.top_level]
        self.top_address = self._address_of_raw(top_block) + (
            ((self.separation & 2) << 0xB) if self.shift else 0)
        self._entries = None

    @classmethod
    def open(cls, path):
        stream = open(path, "rb")
        try:
            return cls(stream, os.fstat(stream.fileno()).st_size, Path(path).name)
        except BaseException:
            stream.close()
            raise

    def close(self):
        self.stream.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # Block arithmetic (Free60 / Velocity layout).
    def _address_of_raw(self, raw):
        return (raw << 12) + self.base

    def _physical(self, block):
        shift = self.shift
        raw = (((block + 0xAA) // 0xAA) << shift) + block
        if block >= 0xAA:
            raw += ((block + 0x70E4) // 0x70E4) << shift
            if block >= 0x70E4:
                raw += 1 << shift
        return raw

    def _level0_raw(self, block):
        if block < 0xAA:
            return 0
        raw = (block // 0xAA) * self.step[0] + (((block // 0x70E4) + 1) << self.shift)
        return raw if block // 0x70E4 == 0 else raw + (1 << self.shift)

    def _level1_raw(self, block):
        if block < 0x70E4:
            return self.step[0]
        return (1 << self.shift) + self.step[1] * (block // 0x70E4)

    def _status(self, address):
        return _read_exact(self.stream, address + 0x14, 1)[0]

    def _hash_entry(self, block):
        if block >= self.allocated:
            raise MediaError(f"{self.label}: block {block} is outside the package.")
        address = self._address_of_raw(self._level0_raw(block)) + (block % 0xAA) * 0x18
        if self.shift:
            if self.top_level == 0:
                address += (self.separation & 2) << 0xB
            elif self.top_level == 1:
                address += (self._status(self.top_address + (block // 0xAA) * 0x18) & 0x40) << 6
            else:
                level1 = (self._status(self.top_address + (block // 0x70E4) * 0x18) & 0x40) << 6
                position = (self._address_of_raw(self._level1_raw(block)) + level1
                            + ((block // 0xAA) % 0xAA) * 0x18)
                address += (self._status(position) & 0x40) << 6
        return _read_exact(self.stream, address, 0x18)

    def _block(self, block, length=0x1000):
        address = self._address_of_raw(self._physical(block))
        if address + 0x1000 > self.size:
            data = _read_exact(self.stream, address, min(0x1000, self.size - address))
            data += b"\0" * (0x1000 - len(data))
        else:
            data = _read_exact(self.stream, address, 0x1000)
        entry = self._hash_entry(block)
        if sha1(data).digest() != entry[:20]:
            raise MediaError(f"{self.label}: block {block} fails its hash check (damaged package).")
        return data[:length], _u24be(entry, 0x15)

    def _chain(self, start, count, consecutive):
        block = start
        for index in range(count):
            if block >= self.allocated:
                raise MediaError(f"{self.label}: broken block chain.")
            yield block
            if consecutive:
                block += 1
            elif index + 1 < count:
                block = _u24be(self._hash_entry(block), 0x15)

    def entries(self):
        """[(parts, is_folder, start, blocks, size, consecutive)] for every live table entry."""
        if self._entries is not None:
            return self._entries
        if self.table_blocks == 0 or self.table_blocks > 0x1000:
            raise MediaError(f"{self.label}: corrupt file table.")
        table = b"".join(self._block(block)[0] for block in
                         self._chain(self.table_start, self.table_blocks, False))
        raw = []
        for offset in range(0, len(table), 0x40):
            entry = table[offset:offset + 0x40]
            flags = entry[0x28]
            length = flags & 0x3F
            if length == 0:
                raw.append(None)
                continue
            name = entry[:length].decode("latin-1")
            parent = struct.unpack_from(">h", entry, 0x32)[0]
            raw.append((name, bool(flags & 0x80), bool(flags & 0x40), _u24le(entry, 0x29),
                        _u24le(entry, 0x2F), parent, struct.unpack_from(">I", entry, 0x34)[0]))
        result = []

        def path(index, depth=0):
            name, is_folder, _, _, _, parent, _ = raw[index]
            if depth > MAX_DEPTH:
                raise MediaError(f"{self.label}: folder loop in file table.")
            if parent == -1:
                return (safe_component(name),)
            if not 0 <= parent < len(raw) or raw[parent] is None or not raw[parent][1]:
                raise MediaError(f"{self.label}: an entry names a missing folder.")
            return path(parent, depth + 1) + (safe_component(name),)

        for index, item in enumerate(raw):
            if item is None:
                continue
            name, is_folder, consecutive, blocks, start, _, size = item
            if not is_folder and (size > MAX_FILE_BYTES or blocks < (size + 0xFFF) >> 12):
                raise MediaError(f"{self.label}: corrupt entry for {name}.")
            result.append((path(index), is_folder, start, blocks, size, consecutive))
            if len(result) > MAX_ENTRIES:
                raise MediaError(f"{self.label}: too many entries.")
        self._entries = result
        return result

    def files(self):
        """{casefolded posix path: entry} for files only."""
        return {"/".join(e[0]).casefold(): e for e in self.entries() if not e[1]}

    def chunks(self, entry):
        _, _, start, blocks, size, consecutive = entry
        remaining = size
        for block in self._chain(start, (size + 0xFFF) >> 12, consecutive):
            data, _ = self._block(block, min(0x1000, remaining))
            remaining -= len(data)
            yield data

    def read(self, entry):
        return b"".join(self.chunks(entry))

    def extract(self, destination, progress=None):
        """Extract every file below destination; returns {posix path: (size, sha256)}."""
        result = {}
        for entry in self.entries():
            target = safe_target(destination, entry[0])
            if entry[1]:
                target.mkdir(parents=True, exist_ok=True)
                continue
            result["/".join(entry[0])] = (entry[4], _write_stream(self.chunks(entry), target, entry[4], progress))
        return result

    def license_mask(self):
        mask = 0
        for license_id, bits, flags in self.licenses:
            if flags:
                mask |= bits
        return mask

    def xenia_header(self, file_name):
        """The 332-byte Headers/<content type>/<name>.header record Xenia writes when it installs
        this package: XCONTENT_AGGREGATE_DATA (big-endian device 1, content type, display name
        UTF-16BE[128], file name[42], xuid 0, title id) and the little-endian license mask."""
        name = file_name.encode("ascii")
        if len(name) > 42:
            raise MediaError(f"{self.label}: package file name too long for a content header.")
        display = self.display_name.encode("utf-16-be")[:0xFE]
        record = bytearray(0x14C)
        struct.pack_into(">II", record, 0, 1, self.content_type)
        record[8:8 + len(display)] = display
        record[0x108:0x108 + len(name)] = name
        struct.pack_into(">QI", record, 0x138, 0, self.title_id)
        struct.pack_into("<I", record, 0x148, self.license_mask())
        return bytes(record)


# ------------------------------------------------------------------------------- EB BIG v3
class EbBigArchive:
    """An EA "EB" version 3 archive (the game's databigs/*.big). Header (big-endian): 'EB', version 3,
    entry count, flags, name table offset/size, name entry length, path entry length, path count.
    Entries (0x30, 16 bytes each): data offset >> 4, reserved, size, name hash. Name entries: path
    index (u16) + name. Path entries follow the names, aligned to 16 bytes. Entries are stored as the
    game reads them (compressed members keep their own chunk header), so they are copied as is."""

    def __init__(self, stream, size, label="archive"):
        self.label = label
        head = _read_exact(stream, 0, 0x30)
        if head[:2] != b"EB" or struct.unpack_from(">H", head, 2)[0] != 3:
            raise MediaError(f"{label}: not an EB v3 archive.")
        count = struct.unpack_from(">I", head, 4)[0]
        name_offset, name_size = struct.unpack_from(">II", head, 0x0C)
        name_length, path_length = head[0x14], head[0x15]
        path_count = struct.unpack_from(">H", head, 0x16)[0]
        if (count > MAX_ENTRIES or name_length < 3 or 0x30 + count * 16 > size
                or name_offset + name_size > size or name_size > 64 << 20):
            raise MediaError(f"{label}: corrupt archive header.")
        table = _read_exact(stream, 0x30, count * 16)
        names = _read_exact(stream, name_offset, name_size)
        path_start = ((name_offset + count * name_length + 15) & ~15) - name_offset
        if path_start + path_count * path_length > len(names):
            raise MediaError(f"{label}: corrupt path table.")
        paths = []
        for index in range(path_count):
            raw = names[path_start + index * path_length:path_start + (index + 1) * path_length]
            text = raw.split(b"\0")[0].decode("latin-1").replace("\\", "/").strip("/")
            paths.append(tuple(safe_component(part) for part in text.split("/") if part not in ("", ".")))
        self.entries = []
        for index in range(count):
            offset, _, length, _ = struct.unpack_from(">IIII", table, index * 16)
            record = names[index * name_length:(index + 1) * name_length]
            folder = struct.unpack_from(">H", record, 0)[0]
            name = record[2:].split(b"\0")[0].decode("latin-1")
            if folder >= len(paths) and path_count:
                raise MediaError(f"{label}: entry {name} names a missing folder.")
            parts = (paths[folder] if path_count else ()) + (safe_component(name),)
            if (offset << 4) + length > size or len(parts) > MAX_DEPTH:
                raise MediaError(f"{label}: entry {name} is outside the archive.")
            self.entries.append((parts, offset << 4, length))


def _span_chunks(stream, offset, length):
    while length:
        data = _read_exact(stream, offset, min(CHUNK, length))
        offset += len(data)
        length -= len(data)
        yield data


def big_entries(path):
    with open(path, "rb") as stream:
        return EbBigArchive(stream, os.fstat(stream.fileno()).st_size, Path(path).name).entries


def extract_big(path, destination, progress=None, refuse=(), select=None):
    """Copy the members of an EB archive to destination/<member path> (as stored, the way the game's
    loose data folders hold them). refuse: casefolded paths that must not be replaced. select:
    optional {member path: destination parts} to copy only some members to chosen places."""
    result = {}
    with open(path, "rb") as stream:
        archive = EbBigArchive(stream, os.fstat(stream.fileno()).st_size, Path(path).name)
        for parts, offset, length in archive.entries:
            key = "/".join(parts)
            if select is not None:
                if key not in select:
                    continue
                parts = select[key]
                key = "/".join(parts)
            if key.casefold() in refuse:
                raise MediaError(f"{Path(path).name}: {key} would replace another extracted file.")
            target = safe_target(destination, parts)
            result[key] = (length, _write_stream(_span_chunks(stream, offset, length), target, length, progress))
    return result


# ------------------------------------------------------------------------------------- zip
def zip_members(path):
    """[(name, size, magic)] of a zip's file members (first bytes read through zipfile only)."""
    found = []
    with zipfile.ZipFile(path) as archive:
        infos = archive.infolist()
        if len(infos) > MAX_ZIP_MEMBERS:
            raise MediaError(f"{Path(path).name}: too many zip members.")
        for info in infos:
            if info.is_dir() or info.file_size == 0:
                continue
            try:
                with archive.open(info) as member:
                    magic = member.read(8)
            except (RuntimeError, NotImplementedError, zipfile.BadZipFile, OSError):
                magic = b""  # encrypted or unsupported compression
            found.append((info.filename, info.file_size, magic))
    return found


def open_zip_member(path, name, limit, spool=None):
    """A seekable copy of one zip member: in memory when small, else in the spool folder."""
    with zipfile.ZipFile(path) as archive:
        info = archive.getinfo(name)
        if info.file_size > limit:
            raise MediaError(f"{Path(path).name}: member too large: {name}")
        with archive.open(info) as member:
            if info.file_size <= (256 << 20) or spool is None:
                data = member.read(limit + 1)
                if len(data) != info.file_size:
                    raise MediaError(f"{Path(path).name}: member size differs: {name}")
                return io.BytesIO(data), info.file_size
            spool.mkdir(parents=True, exist_ok=True)
            target = spool / ("member-" + sha256(f"{path}|{name}".encode()).hexdigest()[:16] + ".bin")
            _write_stream(iter(lambda: member.read(CHUNK), b""), target, info.file_size)
            return open(target, "rb"), info.file_size


def sniff(path):
    """'xdvdfs', 'stfs', 'zip', 'rar', '7z' or None, from the file's own bytes."""
    try:
        with open(path, "rb") as stream:
            head = stream.read(8)
    except OSError:
        return None
    if head[:4] in STFS_MAGICS:
        return "stfs"
    if head[:4] in ZIP_MAGICS:
        return "zip"
    if head[:6] == RAR_MAGIC:
        return "rar"
    if head[:6] == SEVENZIP_MAGIC:
        return "7z"
    if XdvdfsImage.probe(path):
        return "xdvdfs"
    return None


def quick_identity(path, size=None):
    """A short identity of a large input (size, first and last MiB) without reading all of it."""
    with open(path, "rb") as stream:
        size = os.fstat(stream.fileno()).st_size if size is None else size
        hasher = sha256(str(size).encode())
        hasher.update(stream.read(CHUNK))
        if size > CHUNK:
            stream.seek(max(CHUNK, size - CHUNK))
            hasher.update(stream.read(CHUNK))
    return hasher.hexdigest()

"""Finish the prebuilt game executable with the code compiled from the player's own game files.

The release contains the executable exactly as the release PC linked it, except that every byte that
comes from the game (the translated functions, their tables and unwind data) is blank. Setup compiles
those files on the player's PC (native/title/guest-kit, no Microsoft files needed) and this module
puts each compiled section at its recorded place and resolves its addresses, as the linker did.
The result must have the release executable's exact SHA-256, or it is refused.
"""
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import zlib

KINDS = ('.text', '.rdata', '.data', '.xdata')
COMDAT = 0x1000
IMAGE_BASE = 0x140000000


def read_object(data):
    """Sections and symbols of a COFF object (regular or /bigobj)."""
    if data[:4] == b'\0\0\xff\xff':
        raise ValueError('Unexpected big object file')
    machine, count, _, symbols_at, symbol_count, optional, _ = struct.unpack_from('<HHIIIHH', data, 0)
    if machine != 0x8664 or optional:
        raise ValueError('Expected an x64 object file')
    strings_at = symbols_at + symbol_count * 18

    def text(raw):
        if raw[:4] == b'\0\0\0\0':
            start = strings_at + struct.unpack_from('<I', raw, 4)[0]
            return data[start:data.index(b'\0', start)].decode('latin-1')
        return raw.rstrip(b'\0').decode('latin-1')

    sections = []
    for i in range(count):
        raw, _, _, size, at, relocs_at, _, relocs, _, flags = struct.unpack_from('<8sIIIIIIHHI', data, 20 + i * 40)
        name = raw.rstrip(b'\0').decode('latin-1')
        if name.startswith('/'):
            start = strings_at + int(name[1:])
            name = data[start:data.index(b'\0', start)].decode('latin-1')
        if flags & 0x01000000 and relocs == 0xFFFF:  # more than 65534 relocations
            relocs = struct.unpack_from('<I', data, relocs_at)[0]
            relocs_at, relocs = relocs_at + 10, relocs - 1
        sections.append({'name': name, 'size': size, 'at': at, 'relocsAt': relocs_at,
                         'relocs': relocs, 'flags': flags})
    symbols, i = {}, 0
    while i < symbol_count:
        raw, value, section, _, kind, aux = struct.unpack_from('<8sIhHBB', data, symbols_at + i * 18)
        default = struct.unpack_from('<I', data, symbols_at + (i + 1) * 18)[0] if kind == 105 and aux else None
        symbols[i] = (text(raw), value, section, default)
        i += 1 + aux
    return sections, symbols


def placed_sections(sections):
    """Index (from 1) of the sections that hold game-derived bytes."""
    return [i for i, s in enumerate(sections, 1)
            if s['size'] and s['at'] and not s['flags'] & COMDAT and s['name'] in KINDS]


def resolver(symbols, places, known):
    """symbol index -> RVA. 'places': section number -> RVA; 'known': name -> RVA from the release link."""
    done = {}

    def rva(index):
        if index not in done:
            name, value, section, default = symbols[index]
            if name in known:
                done[index] = known[name]
            elif section > 0 and section in places:
                done[index] = places[section] + value
            elif default is not None:
                done[index] = rva(default)
            else:
                raise ValueError(f'Unresolved name in a compiled game file: {name}')
        return done[index]
    return rva


def relocate(data, section, place, rva):
    out = bytearray(data[section['at']:section['at'] + section['size']])
    at, count = section['relocsAt'], section['relocs']
    get, put = struct.unpack_from, struct.pack_into
    for offset, index, kind in struct.iter_unpack('<IIH', data[at:at + count * 10]):
        target = rva(index)
        if 4 <= kind <= 9:  # REL32 .. REL32_5
            put('<i', out, offset, get('<i', out, offset)[0] + target - (place + offset + kind))
        elif kind == 3:  # ADDR32NB
            put('<I', out, offset, get('<I', out, offset)[0] + target)
        elif kind == 1:  # ADDR64
            put('<Q', out, offset, get('<Q', out, offset)[0] + target + IMAGE_BASE)
        else:
            raise ValueError(f'Unexpected relocation type {kind}')
    return out


def file_offset(image, rva):
    pe = struct.unpack_from('<I', image, 0x3C)[0]
    count, optional = struct.unpack_from('<H', image, pe + 6)[0], struct.unpack_from('<H', image, pe + 20)[0]
    for i in range(count):
        _, start, raw_size, raw = struct.unpack_from('<IIII', image, pe + 24 + optional + i * 40 + 8)
        if start <= rva < start + raw_size:
            return raw + rva - start
    raise ValueError('Address outside the executable')


def finish(folder, objects, target):
    """Write the finished executable. 'objects' is the folder with <source name>.obj files."""
    record = json.loads((folder / 'title-image.json').read_text(encoding='utf-8'))
    packed = (folder / 'title-image.bin').read_bytes()
    if sha256(packed).hexdigest() != record['packedSha256']:
        raise ValueError('The prebuilt game executable in this release is damaged. Download the release again.')
    image = bytearray(zlib.decompress(packed))
    for name, item in record['objects'].items():
        data = (objects / name).read_bytes()
        if sha256(data).hexdigest() != item['sha256']:
            raise ValueError(f'{name} differs from the release build. Run setup again; if it repeats, '
                             'send the setup log.')
        sections, symbols = read_object(data)
        places = {int(number): rva for number, rva in item['places'].items()}
        rva = resolver(symbols, places, record['names'])
        for number, place in places.items():
            section = sections[number - 1]
            start = file_offset(image, place)
            image[start:start + section['size']] = relocate(data, section, place, rva)
    actual = sha256(image).hexdigest()
    if actual != record['titleSha256']:
        raise ValueError(f"The finished game executable differs from the release build ({actual}).")
    target.write_bytes(image)
    return actual


def prepare(linked, lld_map, symbol_map, objects, folder):
    """Release PC: blank the game-derived bytes of a linked executable and record their places."""
    image = bytearray(linked.read_bytes())
    title = sha256(image).hexdigest()
    prefixes = (objects.as_posix().lower() + '/', 'objects/')  # the release link names them relative
    found = {}
    for line in lld_map.read_text(encoding='utf-8', errors='replace').splitlines():
        m = re.match(r'([0-9a-f]{8}) ([0-9a-f]{8}) +\d+ {9}(\S.*\.obj):\((\S+)\)$', line)
        if m and m.group(3).lower().startswith(prefixes) and int(m.group(2), 16):
            found.setdefault((Path(m.group(3)).name, m.group(4)), []).append((int(m.group(1), 16), int(m.group(2), 16)))
    addresses = {}
    for line in symbol_map.read_text(encoding='utf-8', errors='replace').splitlines():
        m = re.match(r' [0-9a-f]{4}:[0-9a-f]{8} +(\S+) +([0-9a-f]{16}) ', line)
        if m:
            addresses[m.group(1)] = int(m.group(2), 16) - IMAGE_BASE
    parsed, all_places = {}, {}
    for path in sorted(objects.glob('*.obj')):
        data = path.read_bytes()
        sections, symbols = read_object(data)
        places, used = {}, set()
        for number in placed_sections(sections):
            section = sections[number - 1]
            options = [rva for rva, size in found.get((path.name, section['name']), [])
                       if size == section['size'] and rva not in used]
            if not options:
                raise ValueError(f'{path.name}: section {number} {section["name"]} is not in the map')
            places[number] = options[0]
            used.add(options[0])
        parsed[path.name] = (data, sections, symbols)
        all_places[path.name] = places
    own = {}
    for name, (_, _, symbols) in parsed.items():
        for symbol, value, section, _ in symbols.values():
            if section in all_places[name]:
                own.setdefault((name, symbol), all_places[name][section] + value)
    names = {}
    for name, (data, sections, symbols) in parsed.items():
        for number in all_places[name]:
            section = sections[number - 1]
            for _, index, _ in struct.iter_unpack('<IIH', data[section['relocsAt']:][:section['relocs'] * 10]):
                symbol, _, where, default = symbols[index]
                if where in all_places[name]:
                    continue
                if default is not None and symbols[default][2] in all_places[name]:
                    here = all_places[name][symbols[default][2]] + symbols[default][1]
                    if addresses.get(symbol, here) == here:
                        continue
                if symbol not in addresses:
                    raise ValueError(f'{symbol} ({name}) is not in the symbol map')
                names[symbol] = addresses[symbol]
    blank = 0
    for name, (data, sections, symbols) in parsed.items():
        rva = resolver(symbols, all_places[name], names)
        for number, place in all_places[name].items():
            section = sections[number - 1]
            start = file_offset(image, place)
            if image[start:start + section['size']] != relocate(data, section, place, rva):
                raise ValueError(f'{name}: section {number} ({section["name"]}) does not match the linked executable')
            image[start:start + section['size']] = bytes(section['size'])
            blank += section['size']
    packed = zlib.compress(bytes(image), 9)
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'title-image.bin').write_bytes(packed)
    record = {'format': 1, 'titleSha256': title, 'titleBytes': len(image), 'blankBytes': blank,
              'packedSha256': sha256(packed).hexdigest(), 'names': dict(sorted(names.items())),
              'objects': {name: {'sha256': sha256(parsed[name][0]).hexdigest(),
                                 'places': all_places[name]} for name in sorted(parsed)}}
    (folder / 'title-image.json').write_text(json.dumps(record, indent=1) + '\n', encoding='utf-8')
    return record

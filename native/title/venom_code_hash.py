"""Venom Online M0.4: symbol-level code hash of COFF (x64) objects and PE images.

Object mode: for every code section (IMAGE_SCN_CNT_CODE) of every object, hash the raw
bytes together with its relocations rendered as (offset, type, target symbol name), keyed
by the section's COMDAT/leader symbol name. Debug sections (.debug$S/.debug$T, which carry
paths and type records) are deliberately excluded: they do not execute. The per-object and
overall digests are what the simulation identity records as "the code hash of the
simulation object files".

Image mode: hash of each executable section's raw data in a linked PE (.text etc.).

Usage:
  python -I venom_code_hash.py objects <obj> [<obj> ...] [--json out.json]
  python -I venom_code_hash.py image <exe-or-dll> [...]
"""
from hashlib import sha256
import json
from pathlib import Path
import struct
import sys

SCN_CNT_CODE = 0x00000020
SCN_LNK_COMDAT = 0x00001000


def _name(raw, strtab):
    if raw[:4] == b'\0\0\0\0':
        off = struct.unpack_from('<I', raw, 4)[0]
        end = strtab.index(b'\0', off)
        return strtab[off:end].decode('utf-8', 'replace')
    return raw.rstrip(b'\0').decode('utf-8', 'replace')


def parse_object(data):
    machine, nsec, _ts, symptr, nsym, opt, _ch = struct.unpack_from('<HHIIIHH', data, 0)
    bigobj = False
    if machine == 0 and nsec == 0xFFFF:  # /bigobj ANON_OBJECT_HEADER_BIGOBJ
        bigobj = True
        (_sig1, _sig2, _ver, machine, _ts, _clsid, _sz, _flags, _md, _mo, nsec, symptr,
         nsym) = struct.unpack_from('<HHHHI16sIIIIIII', data, 0)
        sec_off = 56
        symsize = 20
    else:
        sec_off = 20 + opt
        symsize = 18
    strtab_off = symptr + nsym * symsize
    strtab = data[strtab_off:]
    sections = []
    for i in range(nsec):
        o = sec_off + 40 * i
        raw = data[o:o + 8]
        (_vs, _va, size, rawptr, relptr, _ln, nrel, _nln, chars) = struct.unpack_from('<IIIIIIHHI', data, o + 8)
        if chars & 0x01000000 and nrel == 0xFFFF:  # IMAGE_SCN_LNK_NRELOC_OVFL
            nrel = struct.unpack_from('<I', data, relptr)[0] - 1
            relptr += 10
        sname = _name(raw, strtab) if not raw.startswith(b'/') else \
            strtab[int(raw[1:].rstrip(b'\0')):].split(b'\0', 1)[0].decode()
        sections.append({'name': sname, 'size': size, 'raw': rawptr, 'rel': relptr, 'nrel': nrel,
                         'chars': chars})
    symbols = []
    i = 0
    leader = {}
    funcs = {}  # section number -> [(offset, name)] for function symbols (DTYPE_FUNCTION)
    while i < nsym:
        o = symptr + i * symsize
        raw = data[o:o + 8]
        if bigobj:
            value, secnum, typ, cls, naux = struct.unpack_from('<IiHBB', data, o + 8)
        else:
            value, secnum, typ, cls, naux = struct.unpack_from('<IhHBB', data, o + 8)
        name = _name(raw, strtab)
        symbols.append(name)
        for _ in range(naux):
            symbols.append(None)
        # first external/static non-section symbol defined in a COMDAT section names it
        if secnum > 0 and naux == 0 and secnum not in leader and cls in (2, 3) and \
                not name.startswith('.') and not name.startswith('$'):
            leader[secnum] = name
        if secnum > 0 and (typ >> 4) == 2 and cls in (2, 3):
            funcs.setdefault(secnum, []).append((value, name))
        i += 1 + naux
    return sections, symbols, leader, funcs


def object_code_hash(path):
    data = Path(path).read_bytes()
    sections, symbols, leader, funcs = parse_object(data)
    per = {}

    def put(key, digest):
        k, n = key, 1  # disambiguate duplicate keys deterministically
        while k in per:
            n += 1
            k = f'{key}~{n}'
        per[k] = digest

    for idx, s in enumerate(sections, 1):
        if not (s['chars'] & SCN_CNT_CODE) or s['size'] == 0:
            continue
        relocs = []
        for r in range(s['nrel']):
            off, symidx, typ = struct.unpack_from('<IIH', data, s['rel'] + 10 * r)
            target = symbols[symidx] if symidx < len(symbols) else '?'
            relocs.append((off, typ, target))
        # Split a shared section into function ranges; a COMDAT section is one function.
        starts = sorted(set(funcs.get(idx, [])))
        if not starts or starts[0][0] != 0:
            starts.insert(0, (0, f"{s['name']}#{leader.get(idx, idx)}"))
        for j, (start, name) in enumerate(starts):
            end = starts[j + 1][0] if j + 1 < len(starts) else s['size']
            if end <= start:
                continue
            h = sha256()
            h.update(data[s['raw'] + start:s['raw'] + end])
            for off, typ, target in relocs:
                if start <= off < end:
                    h.update(f'|{off - start}:{typ}:{target}'.encode('utf-8', 'replace'))
            put(name, h.hexdigest())
    total = sha256()
    for k in sorted(per):
        total.update(f'{k}={per[k]}\n'.encode('utf-8', 'replace'))
    return {'codeSections': len(per), 'sha256': total.hexdigest(), 'symbols': per}


def image_code_hash(path):
    data = Path(path).read_bytes()
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    nsec = struct.unpack_from('<H', data, pe + 6)[0]
    opt = struct.unpack_from('<H', data, pe + 20)[0]
    sec_off = pe + 24 + opt
    out = {}
    for i in range(nsec):
        o = sec_off + 40 * i
        name = data[o:o + 8].rstrip(b'\0').decode()
        vsize, va, rsize, rptr = struct.unpack_from('<IIII', data, o + 8)
        chars = struct.unpack_from('<I', data, o + 36)[0]
        if chars & SCN_CNT_CODE or chars & 0x20000000:
            out[name] = {'virtualSize': vsize, 'sha256': sha256(data[rptr:rptr + min(vsize, rsize)]).hexdigest()}
    return out


def main():
    mode = sys.argv[1]
    args = sys.argv[2:]
    out_json = None
    if '--json' in args:
        i = args.index('--json')
        out_json = args[i + 1]
        args = args[:i] + args[i + 2:]
    if mode == 'objects':
        result = {}
        for p in args:
            r = object_code_hash(p)
            result[Path(p).name] = r
        total = sha256()
        for name in sorted(result):
            total.update(f"{name}={result[name]['sha256']}\n".encode())
        summary = {'objects': len(result), 'simulationCodeSha256': total.hexdigest(),
                   'perObject': {k: v['sha256'] for k, v in sorted(result.items())}}
        if out_json:
            Path(out_json).write_text(json.dumps({'summary': summary, 'detail': result}, indent=1))
        print(json.dumps({k: v for k, v in summary.items() if k != 'perObject'}, indent=1))
    else:
        for p in args:
            print(Path(p).name, json.dumps(image_code_hash(p)))


if __name__ == '__main__':
    main()

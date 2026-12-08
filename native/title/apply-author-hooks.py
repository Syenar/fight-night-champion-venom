from hashlib import sha256
import json
from pathlib import Path
import sys

plan = Path(__file__).with_name('author-hook-transforms.json')
args = [a for a in sys.argv[1:] if a != '--m04']
# Venom Online M0.4: with --m04 the generator emits the deterministic FP forms. A target's
# identity is then checked on its normalized form (venom_m04_codegen.normalize), which must
# equal the qualified beforeSha256; the authored line edits are applied to the real M0.4
# text and the result is checked the same way against afterSha256.
m04 = '--m04' in sys.argv[1:]
if m04:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from venom_m04_codegen import normalize
generated = Path(args[0])
entries = json.loads(plan.read_text(encoding='utf-8'))

def identity(data):
    return sha256(normalize(data) if m04 else data).hexdigest()

prepared = []
for entry in entries:
    target = generated / entry['file']
    before = target.read_bytes()
    if identity(before) != entry['beforeSha256']:
        raise ValueError(f'Unexpected generated source identity: {target}')
    lines = before.decode('utf-8').replace('\r\n','\n').splitlines(keepends=True)
    for edit in reversed(entry['edits']):
        start = edit['startLineZeroBased']
        lines[start:start + edit['removeLineCount']] = edit['insertLines']
    after = ''.join(lines).encode('utf-8')
    if identity(after) != entry['afterSha256']:
        raise ValueError(f'Unexpected authored-transform output: {target}')
    prepared.append((target, after))
for target, after in prepared:
    target.write_bytes(after)
print(f'Applied authored hooks to {len(prepared)} generated files' + (' (M0.4 normalized identity)' if m04 else ''))

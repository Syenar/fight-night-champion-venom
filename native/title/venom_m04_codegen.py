"""Venom Online M0.4: relate M0.4 generator output to the qualified (pre-M0.4) output.

The M0.4 code generator changes exactly three emitted forms and nothing else:
  std::fma(            -> rex::ppc::venom_fma(            (fmadd/fmsub/fnmadd/fnmsub[s])
  sqrt(                -> rex::ppc::venom_sqrt(           (fres is unchanged; frsqrte, fsqrt[s])
  log2f(X)             -> rex::ppc::venom_log2f(X, true)  (vlogefp, per lane)
Line structure is unchanged, so the authored line-based hook transforms still apply.

normalize() maps M0.4 output back to the qualified form. A generated file whose normalized
hash equals the qualified hash is the qualified file modulo exactly these substitutions,
which is how the online installer qualifies the M0.4 generator against the 431 pinned
materials without new game-derived hashes in the release.
"""
from hashlib import sha256
import re

_LOG2 = re.compile(r'rex::ppc::venom_log2f\(([^;\n]*?), true\)')


def normalize(data: bytes) -> bytes:
    text = data.decode('utf-8')
    text = text.replace('rex::ppc::venom_fma(', 'std::fma(')
    text = text.replace('rex::ppc::venom_sqrt(', 'sqrt(')
    text = _LOG2.sub(r'log2f(\1)', text)
    return text.encode('utf-8')


def normalized_sha256(data: bytes) -> str:
    return sha256(normalize(data)).hexdigest()


def m04_token_counts(data: bytes) -> dict:
    text = data.decode('utf-8')
    return {
        'venom_fma': text.count('rex::ppc::venom_fma('),
        'venom_sqrt': text.count('rex::ppc::venom_sqrt('),
        'venom_log2f': len(_LOG2.findall(text)),
        'residual_std_fma': text.count('std::fma('),
        'residual_log2f': len(re.findall(r'(?<![_\w])log2f\(', text)),
    }


# --- Function-set qualification (partition-independent) ---------------------------------
# The generator assigns functions to recomp.N.cpp translation units by emitted text size,
# so the longer M0.4 forms can move a function to a neighbouring TU (observed once:
# delegate_82DAFF58, recomp.193 -> recomp.179). Every function is an independent external
# definition, so the TU it lands in does not change its code. The online qualification
# therefore checks (a) every non-recomp material per file and (b) the recomp TUs as one
# multiset of normalised function definitions against codegen-function-set.json.
RECOMP_RE = re.compile(r'^venom_fnc_canonical_tu2_recomp\.\d+\.cpp$')
_FUNC_START = re.compile(r'(?m)^(?=DEFINE_REX_FUNC\()')


def split_functions(text: str):
    """Return (prologue, [function definitions]) of one recomp TU."""
    parts = _FUNC_START.split(text)
    return parts[0], [p for p in parts[1:]]


def function_set(texts):
    """Digest of the multiset of normalised function definitions over all recomp TUs."""
    digests = []
    for data in texts:
        _, funcs = split_functions(normalize(data).decode('utf-8'))
        digests.extend(sha256(f.encode('utf-8')).hexdigest() for f in funcs)
    digests.sort()
    total = sha256(('\n'.join(digests) + '\n').encode('ascii')).hexdigest()
    return {'functions': len(digests), 'sha256': total}

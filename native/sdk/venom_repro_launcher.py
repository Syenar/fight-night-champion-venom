"""Venom Online M0.4: compiler/linker launcher for reproducible CMake builds.

CMake's Ninja generator passes absolute paths for sources, include directories and every
file outside the build tree (the SDK's out/ directory lives in the source tree). Those
paths end up in objects (CodeView S_OBJNAME, clang 22's MS-ABI anonymous-namespace hash of
the main file name) and in the PDB, and /Brepro derives the PE timestamp and RSDS GUID from
the PDB. This launcher, set as CMAKE_<LANG>_COMPILER_LAUNCHER and CMAKE_<LANG>_LINKER_LAUNCHER
by build-sdk.py --deterministic, rewrites every argument that contains the stack root into a
path relative to the working directory (Ninja runs in the build directory), then:
  * compile (an argument "-c" is present): adds -Xclang -object-file-name=<relative object>;
  * link: adds /pdbsourcepath:<fixed virtual root> so lld-link makes relative paths absolute
    against the same root in every build folder.
Arguments that do not mention the stack root are passed through unchanged.

  venom_repro_launcher.py <stack-root> <tool> [args...]
"""
import os
import re
import subprocess
import sys

VIRTUAL_ROOT = 'X:\\venom\\build'


def main():
    stack_root = os.path.abspath(sys.argv[1])
    argv = sys.argv[2:]
    cwd = os.getcwd()
    forms = sorted({stack_root, stack_root.replace('\\', '/')}, key=len, reverse=True)
    rel_root = os.path.relpath(stack_root, cwd)
    rel_forms = {stack_root: rel_root, stack_root.replace('\\', '/'): rel_root.replace('\\', '/')}

    patterns = [(re.compile(re.escape(f), re.IGNORECASE), rel_forms[f]) for f in forms]

    def fix(arg):
        for pat, rep in patterns:
            arg = pat.sub(lambda _m: rep, arg)
        return arg

    def fix_arg(arg):
        # Response files (CMake uses them for long link lines): rewrite a sibling copy.
        if arg.startswith('@') and os.path.isfile(arg[1:]):
            src = arg[1:]
            with open(src, 'r', encoding='utf-8', errors='surrogateescape') as f:
                text = f.read()
            fixed = fix(text)
            if fixed == text:
                return arg
            dst = src + '.venom.rsp'
            with open(dst, 'w', encoding='utf-8', errors='surrogateescape') as f:
                f.write(fixed)
            return '@' + dst
        if arg.startswith('-D'):
            # Macro values are not paths clang resolves against the working directory
            # (e.g. o1heap's -DO1HEAP_CONFIG_HEADER="<abs path>" is #include'd relative to
            # the including file), so they are left untouched.
            return arg
        return fix(arg)

    tool, args = argv[0], [fix_arg(a) for a in argv[1:]]
    if '-c' in args:
        if '-o' in args:
            obj = args[args.index('-o') + 1]
            args += ['-Xclang', f'-object-file-name={obj}']
        # CodeView/DWARF compilation directory: a fixed name instead of the build folder.
        args += ['-fdebug-compilation-dir=/venom/build']
        # Relative include/source paths are made absolute by clang with the native
        # (backslash) working directory, which CMake's forward-slash -ffile-prefix-map
        # entries do not match, so map the stack root in both spellings as well.
        for form in sorted({stack_root.replace('/', '\\'), stack_root.replace('\\', '/')}):
            args.append(f'-ffile-prefix-map={form}=/venom/stack')
    elif any(a.startswith('-fuse-ld') for a in args) or os.path.basename(tool).lower().startswith('lld'):
        args += ['-Xlinker', f'/pdbsourcepath:{VIRTUAL_ROOT}'] if not os.path.basename(tool).lower().startswith('lld') \
            else [f'/pdbsourcepath:{VIRTUAL_ROOT}']
    return subprocess.call([tool] + args)


if __name__ == '__main__':
    sys.exit(main())

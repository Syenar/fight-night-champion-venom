from concurrent.futures import ThreadPoolExecutor, as_completed
from hashlib import file_digest
import argparse
import json
import os
from pathlib import Path
import shutil
from string import Template
import subprocess
import sys

PACKAGE = Path(__file__).resolve().parent
TITLE = "venom_fnc_tu2_dlc.exe"
RUNTIME_FILES = ("rexruntimerd.dll", "rexgpu-xenosrd.dll", "TracyClientrd.dll")

def digest(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()

def sync_file(path):
    with path.open("rb+") as stream:
        stream.flush()
        os.fsync(stream.fileno())

def durable_text(path, text):
    with path.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(text)
        stream.flush()
        os.fsync(stream.fileno())

def require_file(path, expected_hash=None):
    if not path.is_file():
        raise FileNotFoundError(path)
    if expected_hash and digest(path) != expected_hash:
        raise ValueError(f"Unexpected SHA-256 for {path}")

def quoted(path):
    return '"' + path.as_posix() + '"'

def arguments():
    parser = argparse.ArgumentParser(description="Generate and build the Venom TU2 Windows title from owned inputs.")
    parser.add_argument("--retail-xex", type=Path, required=True)
    parser.add_argument("--tu2-xexp", type=Path, required=True)
    parser.add_argument("--rexglue", type=Path, required=True, help="Qualified ReXGlue CLI with its DLLs beside it.")
    parser.add_argument("--sdk-source", type=Path, required=True, help="SDK source and populated third-party directories.")
    parser.add_argument("--sdk-build", type=Path, required=True, help="SDK generated include/ and thirdparty/sdl3/include-revision/.")
    parser.add_argument("--sdk-libs", type=Path, required=True, help="Directory holding the qualified SDK link libraries.")
    parser.add_argument("--runtime", type=Path, required=True, help="Directory holding the qualified runtime/GPU/Tracy DLLs.")
    parser.add_argument("--clang23", type=Path, required=True, help="LLVM 23.1.4 clang++.exe.")
    parser.add_argument("--clang22", type=Path, required=True, help="LLVM 22.1.8 clang++.exe and sibling lld-link.exe.")
    parser.add_argument("--output", type=Path, required=True, help="Fresh local output directory.")
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--reuse-from", type=Path,
                        help="v0.1.17: an earlier title output of this install (moved aside by the updater). "
                             "An object whose source, compile command, headers and compilers are all unchanged "
                             "is copied from it instead of recompiled; everything else is compiled as usual.")
    parser.add_argument("--deterministic", action="store_true",
                        help="Venom Online M0.4 profile: pinned toolchain only (refuses others), "
                             "M0.4 codegen identity, deterministic FP flags, reproducible objects/link.")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    for name, value in vars(args).items():
        if isinstance(value, Path):
            setattr(args, name, value.resolve())
    return args

def execute(argv, cwd, env, log):
    with log.open("wb") as stream:
        result = subprocess.run(argv, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT)
        stream.flush()
        os.fsync(stream.fileno())
    if result.returncode:
        raise RuntimeError(f"{Path(argv[0]).name} exited {result.returncode}. See {log}")

HEADER_SUFFIXES = (".h", ".hpp", ".hxx", ".inc", ".inl")

def header_identity(project):
    """SHA-256 over every header the title translation units can include from the project
    (generated and host). SDK headers are the caller's job: the updater offers reuse only
    when the SDK stage was not rebuilt."""
    from hashlib import sha256
    total = sha256()
    for folder in (project / "generated/default", project / "src"):
        for path in sorted(folder.rglob("*")):
            if path.is_file() and path.suffix.lower() in HEADER_SUFFIXES:
                total.update(f"{path.relative_to(project).as_posix()}={digest(path)}\n".encode())
    return total.hexdigest()

class ObjectReuse:
    """v0.1.17: copies unchanged objects from an earlier build of the same install."""

    def __init__(self, old, deterministic, versions, toolchain_identity, project, pch_header_text):
        self.old = old
        self.objects = {}
        self.reason = None
        self.reused = []
        try:
            receipt = json.loads((old / "build-receipt.json").read_text(encoding="utf-8"))
            # Compile commands hold absolute paths; objects do not (-ffile-prefix-map). The old title
            # folder's path is mapped to the new one; every other path (SDK, compilers) must match.
            old_work = Path(receipt["compiledObjects"][0]["object"]).parent.parent
            self.root_map = (old_work.as_posix(), project.parent.as_posix())
            if bool(receipt.get("deterministic")) != bool(deterministic):
                self.reason = "build profile differs"
            elif receipt.get("compilers") != versions or receipt.get("toolchainIdentity") != toolchain_identity:
                self.reason = "compilers differ"
            elif (old / "guest-pch.hxx").read_text(encoding="utf-8").replace(*self.root_map) != pch_header_text:
                self.reason = "precompiled header differs"
            elif header_identity(old / "project") != header_identity(project):
                self.reason = "headers differ"
            else:
                self.objects = {Path(item["object"]).name: item for item in receipt["compiledObjects"]}
        except (OSError, ValueError, KeyError, IndexError) as error:
            self.reason = f"earlier build unreadable ({error})"

    @property
    def active(self):
        return self.reason is None

    def take(self, name, response_text, source, result):
        """Copy objects/<result.name> from the earlier build if it was made from the same inputs."""
        if not self.active:
            return False
        old_object = self.old / "objects" / result.name
        old_response = self.old / "responses" / f"{name}.rsp"
        try:
            if old_response.read_text(encoding="utf-8").replace(*self.root_map) != response_text:
                return False
            # The precompiled header is always rebuilt: clang validates it against header timestamps.
            if result.suffix == ".pch":
                return False
            item = self.objects.get(result.name)
            if not item or item["sourceSha256"] != digest(source) or digest(old_object) != item["objectSha256"]:
                return False
        except OSError:
            return False
        shutil.copyfile(old_object, result)
        sync_file(result)
        self.reused.append(result.name)
        return True

def compiler_version(path, expected):
    line = subprocess.check_output([str(path), "--version"], text=True, encoding="utf-8").splitlines()[0]
    if f"clang version {expected} " not in line:
        raise ValueError(f"{path} reports {line}. Expected LLVM {expected}.")
    return line

def main():
    args = arguments()
    profile_path = PACKAGE / "title-build-profile.json"
    profile = json.loads(profile_path.read_text(encoding="utf-8"))
    for path, key in ((args.retail_xex, "retailXex"), (args.tu2_xexp, "tu2Xexp"), (args.rexglue, "rexglue")):
        require_file(path, profile["inputHashes"][key])
    for name, expected in profile["sdkLibraries"].items():
        require_file(args.sdk_libs / name, expected)
    for name in RUNTIME_FILES:
        require_file(args.runtime / name, profile["runtimeFiles"][name])
    for path in (args.sdk_source / "include/rex/rex_app.h",
                 args.sdk_source / "src/ui/windowed_app_main_sdl.cpp",
                 args.sdk_source / "src/ui/rex_app.cpp",
                 args.sdk_build / "include/rex/version.h"):
        require_file(path)
    compilers = {"clang22": args.clang22, "clang23": args.clang23}
    versions = {key: compiler_version(path, profile["compilerVersions"][key]) for key, path in compilers.items()}
    toolchain = None
    if args.deterministic:
        for folder in (PACKAGE, PACKAGE.parent / "sdk"):
            if (folder / "venom_toolchain.py").is_file():
                sys.path.insert(0, str(folder))
                break
        import venom_toolchain
        lock = next(p for p in (PACKAGE / "venom-toolchain-lock.json", PACKAGE.parent / "sdk/venom-toolchain-lock.json") if p.is_file())
        toolchain = venom_toolchain.verify(args.clang23, args.clang22, lock)
        print(f"deterministic: pinned toolchain verified, identity {toolchain['identity']}", flush=True)
    work = args.output
    work.mkdir(parents=True, exist_ok=False)
    project = work / "project"
    assets = project / "assets"
    generated = project / "generated/default"
    objects = work / "objects"
    responses = work / "responses"
    logs = work / "logs"
    temporary = work / "temp"
    for folder in (assets, generated, objects, responses, logs, temporary):
        folder.mkdir(parents=True)
    env = dict(os.environ, TEMP=str(temporary), TMP=str(temporary))
    determinism = profile.get("venomDeterministic", {}) if args.deterministic else {}
    if args.deterministic:
        env["SOURCE_DATE_EPOCH"] = str(determinism["sourceDateEpoch"])

    shutil.copyfile(args.retail_xex, assets / "default.xex")
    shutil.copyfile(args.tu2_xexp, assets / "default.xexp")
    shutil.copytree(PACKAGE / "src", project / "src")
    manifest = PACKAGE / "venom_fnc_canonical_tu2_manifest.toml"
    shutil.copyfile(manifest, project / manifest.name)
    seed = PACKAGE / "codegen.partition.json"
    shutil.copyfile(seed, generated / seed.name)
    print("Applying TU2 and generating title sources locally.", flush=True)
    execute([str(args.rexglue), "codegen", manifest.name, "--ignore-stamp"], project, env, logs / "codegen.log")
    execute([sys.executable, "-B", str(PACKAGE / "apply-author-hooks.py"), str(generated),
             *(["--m04"] if args.deterministic else [])],
            project, env, logs / "author-hooks.log")

    for generated_file in generated.iterdir():
        if generated_file.is_file(): sync_file(generated_file)

    expected_sources = {entry["file"] for entry in profile["objects"] if entry["kind"] == "generated"}
    actual_sources = {path.name for path in generated.glob("*.cpp")}
    if actual_sources != expected_sources:
        raise ValueError("Generated translation units differ from the build profile")
    pch_header = work / "guest-pch.hxx"
    pch_input = work / "guest-pch.cxx"
    pch = objects / "guest-pch.pch"
    pch_header.write_text(f'#pragma clang system_header\n#include {quoted(generated / "venom_fnc_canonical_tu2_pch.h")}\n',
                          encoding="utf-8")
    pch_input.write_text("// Guest precompiled header translation unit.\n", encoding="utf-8")
    locations = {
        "sdkSource": args.sdk_source.as_posix(), "sdkBuild": args.sdk_build.as_posix(),
        "sdkLibs": args.sdk_libs.as_posix(), "project": project.as_posix(),
        "pchHeader": pch_header.as_posix(), "pch": pch.as_posix(), "work": work.as_posix(),
    }
    pin_flags = ""
    if toolchain:
        pin_flags = " ".join(quoted(Path(f)) if (" " in f or "/" in f) else f for f in toolchain["pinFlags"])

    def response_flags(name):
        flags = Template(profile["compileProfiles"][name]).substitute(locations)
        if args.deterministic:
            flags += " " + Template(determinism["extraCompileFlags"]).substitute(locations) + " " + pin_flags
        return flags

    reuse = None
    if args.reuse_from:
        reuse = ObjectReuse(args.reuse_from, args.deterministic, versions,
                            toolchain["identity"] if toolchain else None, project,
                            pch_header.read_text(encoding="utf-8"))
        print("Reusing unchanged objects from the earlier build." if reuse.active
              else f"Not reusing the earlier build: {reuse.reason}.", flush=True)

    def compile_file(compiler, flags, src, result, name):
        response = responses / f"{name}.rsp"
        if args.deterministic and result.suffix != ".pch":
            # CodeView S_OBJNAME would otherwise record the absolute output path.
            flags += f" -Xclang -object-file-name={result.name}"
        text = f"{flags} -o {quoted(result)} -c {quoted(src)}\n"
        durable_text(response, text)
        if reuse and reuse.take(name, text, src, result):
            return
        execute([str(compiler), "@" + response.as_posix()], work, env, logs / f"{name}.log")
        sync_file(result)

    compile_file(args.clang23, response_flags("precompile"), pch_input, pch, "precompile")
    source_roots = {"generated": generated, "host": project / "src", "sdk-ui": args.sdk_source / "src/ui"}
    inventory = []
    for index, entry in enumerate(profile["objects"]):
        src = source_roots[entry["kind"]] / entry["file"]
        require_file(src)
        name = f"{index:03d}-{src.name}"
        result = objects / f"{name}.obj"
        inventory.append((entry, src, name, result))

    def compile_unit(job):
        entry, src, name, result = job
        compile_file(compilers[entry["compiler"]], response_flags(entry["profile"]), src, result, name)
        return {"source": str(src), "sourceSha256": digest(src), "object": str(result), "objectSha256": digest(result)}

    print(f"Compiling {len(inventory)} title translation units ({args.jobs} at a time).", flush=True)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [pool.submit(compile_unit, job) for job in inventory]
        for done, future in enumerate(as_completed(futures), 1):
            try:
                future.result()
            except Exception:
                for pending in futures:
                    pending.cancel()
                raise
            if done % 25 == 0 or done == len(futures):
                print(f"{done}/{len(futures)} compiled", flush=True)
    compiled = [future.result() for future in futures]
    if reuse and reuse.active:
        print(f"Reused {len(reuse.reused)} unchanged files; compiled {len(inventory) + 1 - len(reuse.reused)}.", flush=True)

    title = work / TITLE
    response = responses / "link.rsp"
    link_objects = " ".join(quoted(job[3]) for job in inventory)
    if args.deterministic:
        # Relative object paths (the link runs in work/) keep the PDB, and so the /Brepro
        # signature and timestamp, independent of the output folder.
        link_objects = " ".join(quoted(job[3].relative_to(work)) for job in inventory)
    link_locations = dict(locations)
    out_title, out_lib, out_pdb = title, title.with_suffix(".lib"), title.with_suffix(".pdb")
    if args.deterministic:
        # Whole-file reproducibility: every path on the link line relative to work/ (the link's
        # working directory) and a fixed /pdbsourcepath, so the PDB, and the /Brepro timestamp
        # and RSDS GUID derived from it, do not depend on the output folder.
        link_locations["sdkLibs"] = Path(os.path.relpath(args.sdk_libs, work)).as_posix()
        out_title, out_lib, out_pdb = (Path(p.name) for p in (out_title, out_lib, out_pdb))
    libs = Template(profile["linkLibraries"]).substitute(link_locations)
    link_flags = profile["linkFlags"]
    if args.deterministic:
        link_flags += " " + determinism["extraLinkFlags"] + " " + pin_flags
    durable_text(response, f"{link_flags} {link_objects} {libs} -o {quoted(out_title)} "
                        f'-Xlinker /MANIFEST:EMBED -Xlinker "/implib:{out_lib.as_posix()}" '
                        f'-Xlinker "/pdb:{out_pdb.as_posix()}" -Xlinker /version:0.0\n')
    execute([str(args.clang22), "@" + response.as_posix()], work, env, logs / "link.log")
    sync_file(title)
    for name in RUNTIME_FILES:
        shutil.copyfile(args.runtime / name, work / name)
        sync_file(work / name)
        require_file(work / name, profile["runtimeFiles"][name])
    receipt = {
        "inputs": profile["inputHashes"], "sdkLibraries": profile["sdkLibraries"],
        "sdkUiSourceHashes": {item["source"]: item["sourceSha256"] for item in compiled if item["source"].startswith(str(args.sdk_source))},
        "runtimeFiles": profile["runtimeFiles"], "compilers": versions,
        "manifestSha256": digest(manifest), "partitionSeedSha256": digest(seed),
        "hookSpecSha256": digest(PACKAGE / "author-hook-transforms.json"), "buildProfileSha256": digest(profile_path),
        "compiledObjects": compiled, "executedLinkResponseSha256": digest(response),
        "titleSha256": digest(title), "runtimeTested": False,
        "deterministic": bool(args.deterministic),
        "toolchainIdentity": toolchain["identity"] if toolchain else None,
        "reusedObjects": sorted(reuse.reused) if reuse else [],
        "reuseRefused": reuse.reason if reuse else None,
    }
    if args.deterministic:
        # Simulation identity input: symbol-level code hash of all title objects (M0.4).
        import venom_code_hash
        # v0.1.17: hashed in parallel processes (about 0.8 s of Python per object).
        from concurrent.futures import ProcessPoolExecutor
        paths = [item["object"] for item in compiled]
        with ProcessPoolExecutor(max_workers=min(args.jobs, 61)) as pool:
            hashes = list(pool.map(venom_code_hash.object_code_hash, paths, chunksize=4))
        code = {Path(path).name: result["sha256"] for path, result in zip(paths, hashes)}
        from hashlib import sha256 as _sha256
        total = _sha256("".join(f"{k}={code[k]}\n" for k in sorted(code)).encode()).hexdigest()
        receipt["simulationObjectCodeSha256"] = total
        receipt["titleImageCode"] = venom_code_hash.image_code_hash(title)
    durable_text(work / "build-receipt.json", json.dumps(receipt, indent=2) + "\n")
    print(f"Built {title} with SHA-256 {receipt['titleSha256']}", flush=True)

if __name__ == "__main__":
    main()

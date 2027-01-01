# Source bundle attribution

The SDK patches and overlay headers target ReXGlue SDK revision c94f5ebdcb3c9d1a460ca48e04f9758448f8d518 from https://github.com/rexglue/rexglue-sdk. Its exact root LICENSE is retained as notices/ReXGlue-LICENSE. The license credits Tom Clay and portions derived from Xenia by Ben Vanik and contributors. The SDK and populated dependency objects are supplied separately by the user; sdk-source-lock.json pins their revisions. Their licenses remain with those separately supplied sources and any privately built binaries.

Bundled APT helpers derive from FNC Reborn by Whompay (https://github.com/whompay/FNCReborn), with FNC Reborn TU2 reference credit (https://github.com/bjarnimaron/FNCReborn-TU2). The exact upstream Apache 2.0 LICENSE and NOTICE are retained in native/installer/apt-tools and native/content-tool. The APT source lock identifies the supplied source hashes. The content helper README preserves its provenance and changes. The authored title hooks and transforms retain their source attribution in the public recipes; no generated game code or game media is included.

The UI is built with Clang/LLVM, the Windows SDK and Microsoft static CRT. The installer build receipt records their compiler/version identities. Windows system DLLs are provided by Windows. This notice does not grant rights to any game, title update, DLC or generated game code.

The installer ZIP (v0.1.28) also holds `native/prebuilt`. Its licenses are in native/installer/windows/notices:

- `compiler/`: clang.exe and compiler headers of LLVM 23.1.4, unmodified, from https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.4 (Apache License 2.0 with LLVM Exceptions, LLVM-LICENSE.txt).
- `engine/` and `title/`: built from the pinned ReXGlue SDK revision above with the patches in native/sdk, native/title/src and native/online. They contain code of the SDK's third-party projects: aes_128, CLI11, Dear ImGui, fmt, glslang, inja, libmspack, o1heap, SDL3, SIMDe, spdlog, SPIRV-Headers, SPIRV-Tools, toml++, Tracy, utfcpp, Vulkan-Headers, Vulkan Memory Allocator and xxHash (one file each in notices), and libsodium (native/online).
- FFmpeg (libavcodec and libavutil, LGPL 2.1 or later, FFmpeg-COPYING.LGPLv2.1.txt) and libmspack (LGPL 2.1, libmspack-COPYING.LIB.txt) are linked into rexruntimerd.dll. Their exact source revisions are pinned in native/sdk/sdk-source-lock.json and come with the SDK's public submodules; native/installer/README.md describes the source build, so the DLL can be rebuilt with changed versions of them.
- `runtime/vc_redist.x64.exe`: Microsoft Visual C++ 2015-2022 Redistributable (x64), unmodified and signed by Microsoft, under Microsoft's license shown by that installer.
- native/title/guest-kit/include/simde: SIMDe (COPYING there). guest-kit/include/rex: headers from or for the ReXGlue SDK (ReXGlue-LICENSE).

Venom Online (v0.1.13; first in the v0.1.12-online-test build): native/online/libsodium-1.0.22 holds the libsodium 1.0.22 source files the installer compiles (src/libsodium, builds/msvc/version.h), from the minisign-verified release tarball, unmodified. libsodium is (c) 2013-2026 Frank Denis and contributors under the ISC License; its LICENSE and AUTHORS files are retained beside it. native/online/{gymlib,netlib,crypto,m5lib} are Venom Online sources.

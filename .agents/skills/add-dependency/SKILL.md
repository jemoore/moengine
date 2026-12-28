---
name: add-dependency
description: Add or update a third-party library in moengine. Use when changing cmake/dependencies.json.
---

# Add or update a dependency

1. The library must be listed in `docs/design/01-architecture.md`, section 2.
   Adding another one is a design decision: explain it there.
2. Read its license file. The license must be in `ALLOWED` in
   `tools/notices.py`. Do not extend that list without the owner's approval.
3. Resolve the release tag to a full commit hash. For annotated tags use the
   `^{}` line:
   `git ls-remote https://github.com/<repo> 'refs/tags/<tag>*'`
4. Hash the archive:
   `curl -sfL https://github.com/<repo>/archive/<commit>.tar.gz | shasum -a 256`
5. Add the entry to `cmake/dependencies.json`. `shipped` is true if any part ends
   up in the editor, the player or an exported game.
   For prebuilt binaries, list `archives` with a URL and SHA-256 per platform,
   as `slang` does. If it is shipped but not downloaded on every platform, put a
   copy of its license in `cmake/licenses/<name>.txt`.
6. Declare it in `cmake/Dependencies.cmake`, with its tests, examples and
   install rules turned off.
7. Run `python3 tools/check.py --fix`, which updates `THIRD_PARTY_NOTICES.md`.
8. When updating, read the release notes and run the `asan` preset. For NVRHI,
   MoltenVK or Slang, also run `python3 tools/graphics_probe.py` on a Mac.

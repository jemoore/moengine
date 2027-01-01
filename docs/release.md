# How to release

All of this is done for each release, with the commit that will be tagged. Write
the results into the pull request that changes the version.

## Before

- [ ] No open bug that crashes a program or loses data.
- [ ] CI passes: `CI` and `Exports`.
- [ ] The last run of `Nightly` passes. It searches for inputs that crash a
      parser, and works in the editor for an hour while watching the memory.
- [ ] `python3 tools/soak.py` passes on a computer with a GPU and a display. It
      takes an hour.
- [ ] `build/release/engine/renderer/moengine_render_benchmark` stays within the
      budgets in [02](design/02-renderer.md), section 10. Write new numbers there.
- [ ] `python3 tools/graphics_probe.py` passes on a Mac. Leave the computer alone
      for these 10 minutes.
- [ ] The dependencies have no known security problems: look at the security
      advisories of each repository in `cmake/dependencies.json`.
- [ ] `THIRD_PARTY_NOTICES.md` is current, which `tools/check.py` tests, and is
      part of an exported game.
- [ ] By hand, on each system that is available: open `examples/skyball` in the
      editor, move something, undo it, play, export, and play the exported game
      with sound and a gamepad.

## The release

1. Set the version in `CMakeLists.txt`, and add the changes to `CHANGELOG.md`.
   New features raise the second number, and corrections the third. What
   [compatibility.md](reference/compatibility.md) promises can only change with
   the first.
2. Merge that by pull request.
3. With the owner's approval, tag the commit as `v1.2.3` and push the tag.

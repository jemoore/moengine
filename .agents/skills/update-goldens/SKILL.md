---
name: update-goldens
description: Handle failing golden image tests in moengine, and update golden images. Use when ExpectMatchesGolden fails or a picture is meant to change.
---

# Golden images

Golden images are in `engine/renderer/tests/golden/`. When a test fails, it
writes the actual image and a map of the differences to
`build/<preset>/golden_failures/`. CI uploads that directory.

1. Look at all three images: golden, actual and difference.
2. Decide which case it is:
   - **The change was not intended:** it is a bug. Fix the code.
   - **It fails on one platform only:** find out why. Do not raise the tolerance.
     Prefer a test with exact expected values, like those in
     `graphics_probe_test.cc`.
   - **The change was intended:** continue.
3. Update with one test at a time:
   `MOENGINE_UPDATE_GOLDENS=1 build/debug/engine/renderer/moengine_renderer_tests --gtest_filter=<test>`
4. Look at the new image. Check it against what the scene should show, such as
   which side is lit, orientation of textures, and edges. A golden image made
   from wrong output protects the bug.
5. Commit the image together with the code that changed it, and say in the
   message what looks different and why.

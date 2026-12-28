---
name: review-changes
description: Review a moengine change before committing it. Use before every commit.
---

# Review changes

1. Run `python3 tools/check.py`. Fix failures first.
2. Read the entire diff: `git diff HEAD`, and `git status` for new files.
3. Check each point against the diff, not from memory:
   - **Correct:** edge cases such as empty, zero, maximum, NaN and repeated
     calls.
   - **Errors:** every `Status` is handled. Bad input cannot reach `MO_CHECK`,
     throw, or cause a huge allocation.
   - **Lifetime:** no reference or view outlives its owner, especially in
     lambdas given to `JobSystem`.
   - **Threads:** shared state is guarded, and no lock is held while calling
     unknown code.
   - **Platforms:** path encoding, file replacement, integer sizes. Windows
     code cannot be compiled on a Mac, so read it twice and wait for CI.
   - **Tests:** would they fail if the code were wrong? Break the code briefly
     to find out if unsure.
   - **API and docs:** clear names, documented headers, design docs in step.
   - **Leftovers:** debug output, commented-out code, unused includes, secrets.
4. Fix what you found, then start again at step 1.
5. Commit one logical change. The message says why.

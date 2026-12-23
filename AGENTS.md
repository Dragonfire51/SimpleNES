NEVER output plain text responses, summaries, or tables while tasks remain in ROADMAP.md. Always invoke a file edit or bash tool call on every turn until all milestones are compiled, tested, and committed.


## Versioning rule (do not skip)

Every change, however small, must bump `EMU_VERSION` in `src/version.h` and add a
matching `kChangelog` entry, because Help > About is the project's change log.

- Fixes and small improvements bump the patch: `0.4.4` -> `0.4.5`.
- A finished milestone bumps the minor and takes a codename: `0.5.0 "Sound"`.
- The release notes for `Latest` repeat the same entries.

The same commit that changes behaviour carries the bump; never leave a code
change without its version entry.

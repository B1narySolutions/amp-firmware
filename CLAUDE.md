# CLAUDE.md

Two firmwares for the capstone amp, each with its own CLAUDE.md:

- `seed/`: the Daisy Seed's audio firmware.
- `touchscreen/`: the ESP32-S3 touchscreen.

`make check` here runs every check that needs no hardware, for both. Run it before merging: CI
(`.github/workflows/ci.yml`) has been switched off since 2026-12-13, and `gh workflow enable ci.yml`
turns it back on.

Both firmwares compile the link protocol, `touchscreen/firmware/main/seed_link_proto/`, and the Seed
compiles the effects and tuner in `touchscreen/seed-dsp/`. A change to either is a change to both
ends.

When the same mistake keeps coming up, add a check instead of a rule here. Keep facts in a comment
beside the code that depends on them, and put plans and results in pull requests, not documents.

Pins, audio routing and power are in
[amp-hardware](https://github.com/B1narySolutions/amp-hardware). Look there before a decision that
depends on the board.

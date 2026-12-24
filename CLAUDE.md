# CLAUDE.md

Two firmwares for the capstone amp, each with its own CLAUDE.md:

- `seed/`: the Daisy Seed's audio firmware.
- `touchscreen/`: the ESP32-S3 touchscreen.

`make check` here runs every check that needs no hardware, for both. CI (`.github/workflows/ci.yml`)
runs the same checks on every pull request and every push to `main`, but nothing blocks a merge while
they fail, so look before merging.

Both firmwares compile the link protocol, `touchscreen/firmware/main/seed_link_proto/`, and the Seed
compiles the effects and tuner in `touchscreen/seed-dsp/`. A change to either is a change to both
ends.

When the same mistake keeps coming up, add a check instead of a rule here. Put plans and results
in pull requests, not documents.

## Comments

Default to none. Nothing checks a comment, and the next agent copies whatever it finds.

- Never write a comment that excuses a workaround. Fix the cause, or stop and say what blocks it.
- Never narrate steps, label sections, restate a name or signature, or record history. Make names,
  types and small functions say it, and make a claim a `static_assert`, a test or a named constant.
- Keep a comment only for what the code can't show: a hardware, compiler or library quirk, a
  measurement, a rejected alternative, a threading or ownership rule, or a unit.
- Check any precise claim ("only when", "never", a number) against the code before writing it, and
  delete the comments a change makes wrong.
- `make check-comments` fails on the worst kinds. For a change to the Seed's comments only, run
  `make check-comment-only` in `seed/`.

## Hardware

Pins, audio routing and power are in
[amp-hardware](https://github.com/B1narySolutions/amp-hardware). Look there before a decision that
depends on the board.

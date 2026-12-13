# Superseded

This builds an old Seed firmware (`1636ef6` plus [a patch](../docs/seed3-link.patch)) from before the
link, effects and tuner moved into [`seed/`](../../seed/). Don't flash it: it doesn't know the rev 2
audio board. Use `make upload` in `seed/` instead.

It is still here because `tools/amp_sim/run.sh` builds the same old commit.

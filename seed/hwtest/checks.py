"""Compares the results with limits.json."""

from __future__ import annotations

import json
import pathlib
from dataclasses import dataclass
from typing import Any

from suite import AUX

LIMITS_PATH = pathlib.Path(__file__).resolve().parent / "limits.json"

PASS = "PASS"
FAIL = "FAIL"
# The test didn't run, e.g. no loopback cable or no firmware check.
SKIP = "SKIP"

MISSING = object()


@dataclass(frozen=True)
class Check:
    name: str
    path: str
    value: Any
    limit: str
    status: str
    why: str


def lookup(results, path):
    value = results
    for key in path.split("."):
        try:
            value = value[int(key)] if isinstance(value, list) else value[key]
        except (KeyError, IndexError, TypeError):
            return MISSING
    return value


def within(value, limit):
    """Returns whether the value passes, and the limit as text."""
    if "equals" in limit:
        return value == limit["equals"], f"= {json.dumps(limit['equals'])}"
    if "abs_max" in limit:
        return value is not None and abs(value) <= limit["abs_max"], f"|x| ≤ {limit['abs_max']}"
    if "min" in limit:
        return value is not None and value >= limit["min"], f"≥ {limit['min']}"
    return value is not None and value <= limit["max"], f"≤ {limit['max']}"


def check(results, limit):
    value = lookup(results, limit["path"])
    if value is MISSING:
        value, text, status = None, "not measured", SKIP
    else:
        ok, text = within(value, limit)
        text = f"{text} {limit.get('unit', '')}".strip()
        status = PASS if ok else FAIL
    return Check(limit["name"], limit["path"], value, text, status, limit.get("why", ""))


def evaluate(results):
    limits = json.loads(LIMITS_PATH.read_text())["checks"]
    routing = results.get("tests", {}).get("routing", {})
    if routing.get("loopback") and routing["in_channel"] == AUX:
        limits = [{**limit, **limit.get("into_aux", {})} for limit in limits]
    return [check(results, limit) for limit in limits]


def failures(checks):
    return [c.name for c in checks if c.status == FAIL]

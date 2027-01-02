"""Writes report.md from the results."""

from checks import FAIL, PASS, SKIP

MARKS = {PASS: "✅ PASS", FAIL: "❌ FAIL", SKIP: "➖ SKIP"}


def format_value(value):
    if isinstance(value, float):
        return f"{value:g}"
    if value is None:
        return "none"
    return str(value)


def table_row(*cells):
    return f"| {' | '.join(cells)} |"


def summary(results, checks):
    meta = results["meta"]
    device = ", ".join(f"{key}={value}" for key, value in results.get("device", {}).items())
    passed, failed, skipped = (sum(c.status == status for c in checks) for status in (PASS, FAIL, SKIP))
    lines = [
        f"# Hardware test: {meta['label'] or meta['started']}",
        "",
        f"- **When:** {meta['started']}",
        f"- **Firmware commit:** {meta['git']}",
        f"- **Device:** {meta['port']} ({device})",
    ]
    if meta.get("notes"):
        lines.append(f"- **Notes:** {meta['notes']}")
    if "error" in results:
        lines.append(f"- **Measurements stopped early:** {results['error']}")
    if "firmware_error" in results:
        lines.append(f"- **Main firmware check not completed:** {results['firmware_error']}")
    lines += [
        "",
        f"**{passed} passed, {failed} failed, {skipped} skipped.** Limits are in `hwtest/limits.json`.",
        "",
        table_row("Check", "Value", "Limit", "Result"),
        "|---|---|---|---|",
    ]
    lines += [table_row(c.name, format_value(c.value), c.limit, MARKS[c.status]) for c in checks]
    return lines


def routing_section(routing):
    found = "found" if routing["loopback"] else "**not found**"
    gains = ", ".join(f"{path} {gain}" for path, gain in routing["gain_matrix_db"].items())
    return [
        "## Setup found",
        "",
        (
            f"Loopback {found}: {routing['loop'] or 'strongest path'} "
            f"(output {routing['output']} → input {routing['input']}), loop gain {routing['loop_gain_db']} dB."
        ),
        f"Gains (dB): {gains}",
    ]


def noise_section(idle, loaded):
    spurs = [
        f"- {spur['freq_hz']} Hz at {spur['level_dbfs']} dBFS ({spur['above_floor_db']} dB above the floor)"
        for spur in idle["spurs"]
    ]
    levels = (
        f"Idle: {idle['noise_dbfs']} dBFS unweighted, {idle['noise_a_dbfs']} dBFS A-weighted, "
        f"DC {idle['dc_offset_fs']} FS."
    )
    if loaded:
        levels += (
            f" With the CPU at {loaded['load_percent']} %: "
            f"{loaded['noise_a_dbfs']} dBFS A-weighted ({loaded['increase_a_db']:+} dB)."
        )
    return [
        "## Noise",
        "",
        levels,
        f"Strongest mains line: {idle['hum']['level_dbfs']} dBFS at {idle['hum']['freq_hz']} Hz.",
        "",
        "Spurs (idle):",
        "",
        *(spurs or ["- none"]),
    ]


def tones_section(tones):
    return [
        "## SNR and distortion",
        "",
        (
            f"Full-scale output arrives at {tones['full_scale_out_at_input_dbfs']} dBFS. "
            f"SNR {tones['snr_db']} dB unweighted, {tones['snr_a_db']} dB A-weighted; "
            f"dynamic range {tones['dynamic_range_a_db']} dB (AES17)."
        ),
        (
            f"At -1 dBFS: THD+N {tones['thdn_-1dBFS_db']} dB ({tones['thdn_-1dBFS_percent']} %), "
            f"THD {tones['thd_-1dBFS_db']} dB, harmonics 2-6: {tones['harmonics_-1dBFS_dbc']} dBc."
        ),
    ]


def sweep_section(sweep):
    return [
        "## Frequency response and latency",
        "",
        (
            f"Latency {sweep['latency_ms']} ms ({sweep['latency_samples']} samples), polarity {sweep['polarity']}. "
            f"-3 dB corners: {format_value(sweep['low_corner_hz'])} Hz and {format_value(sweep['high_corner_hz'])} Hz. "
            f"Deviation 20 Hz-20 kHz: {sweep['dev_20_20k_db']} dB; 40 Hz-15 kHz: {sweep['dev_40_15k_db']} dB."
        ),
    ]


def continuity_section(continuity):
    return [
        "## Continuity",
        "",
        (
            f"{continuity['glitches']} glitches in {continuity['seconds']} s "
            f"with the CPU at {continuity['load_percent']} % "
            f"(residual {continuity['residual_dbfs']} dBFS, threshold {continuity['threshold_dbfs']} dBFS)."
        ),
    ]


def board_section(supply, detect):
    return [
        "## Board signals",
        "",
        f"- +5V: {supply['mean_v']} V, {supply['peak_to_peak_v']} V peak to peak",
        f"- Headphone detect: {'plug in' if detect['plugged_in'] else 'jack empty'}, {detect['changes']} changes",
    ]


def timing_section(timing):
    return [
        f"Test firmware callbacks: {timing['callbacks']}, worst {timing['max_us']} us, {timing['overruns']} overruns."
    ]


def firmware_section(firmware):
    columns = ("avg_us", "peak_us", "headroom_us", "overruns")
    return [
        "## Main firmware",
        "",
        table_row("Mode", "Avg (us)", "Peak (us)", "Headroom (us)", "Overruns"),
        "|---|---|---|---|---|",
        *(
            table_row(amp.get("name", amp["key"]), *(format_value(amp.get(column)) for column in columns))
            for amp in firmware["amps"]
        ),
        "",
        (
            f"{firmware['switches']} model switches, {firmware['switch_failures']} failed; "
            f"slowest {format_value(firmware['switch_seconds_max'])} s as seen from the host."
        ),
    ]


def plots_section(plots):
    return ["## Plots", "", *(f"![{name}]({name})" for name in plots)]


def markdown(results, checks, plots):
    tests = results.get("tests", {})
    sections = [summary(results, checks)]
    if "routing" in tests:
        sections.append(routing_section(tests["routing"]))
    if "noise" in tests:
        sections.append(noise_section(tests["noise"], tests.get("noise_load")))
    if "tones" in tests:
        sections.append(tones_section(tests["tones"]))
    if "sweep" in tests:
        sections.append(sweep_section(tests["sweep"]))
    if "continuity" in tests:
        sections.append(continuity_section(tests["continuity"]))
    if "supply" in tests and "headphone_detect" in tests:
        sections.append(board_section(tests["supply"], tests["headphone_detect"]))
    if "timing" in tests:
        sections.append(timing_section(tests["timing"]))
    if "firmware" in results:
        sections.append(firmware_section(results["firmware"]))
    if plots:
        sections.append(plots_section(plots))
    sections.append(["Captures (stimulus and recording, 32-bit float WAV) are in `captures/`."])
    return "\n\n".join("\n".join(section) for section in sections) + "\n"

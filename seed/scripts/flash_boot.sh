#!/bin/bash
#   bash scripts/flash_boot.sh [IMAGE]       IMAGE (default build/passthrough.bin) into the QSPI
#                                            flash, installing the Daisy bootloader in the internal
#                                            flash first if it is not there
#   bash scripts/flash_boot.sh --restore FILE
#                                            put an internal-flash backup (or any internal-flash
#                                            image) back; this also removes the bootloader
#
# The Daisy bootloader (v6.4) can't read the QSPI flash back: whatever the address, a DFU upload
# returns one 4 KB buffer over and over, without an error. So firmware this script didn't flash
# can't be saved; the images it did flash are in build/flashed/, and passing one as IMAGE puts it
# back. The STM32's own DFU does read the internal flash, which is backed up to build/backups/
# before it is overwritten. Both folders are git-ignored: the files contain the model weights.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/.." && pwd)"
work="$root/build"
mode=boot
image="$work/passthrough.bin"
boot_bin="$root/libs/libDaisy/core/dsy_bootloader_v6_4-intdfu-2000ms.bin"
case "${1:-}" in
    --restore) mode=internal; image="${2:?usage: flash_boot.sh --restore FILE}" ;;
    ?*) image="$1" ;;
esac
[[ -f "$image" ]] || { echo "No $image: build it first (make build, make hwtest-build)." >&2; exit 1; }
if [[ $mode == boot && ! -f "$boot_bin" ]]; then
    echo "Missing $boot_bin: run make install first." >&2
    exit 1
fi
command -v dfu-util >/dev/null || { echo "Run make install first (it installs dfu-util)." >&2; exit 1; }
flashed="$work/flashed"
mkdir -p "$work/backups" "$flashed"

# stm (internal flash, 0x08000000), daisy (QSPI flash, apps at 0x90040000), or none.
dfu_kind() {
    local l
    l=$(dfu-util -l 2>/dev/null | grep '0483:df11' || true)
    if [[ "$l" == *"Internal Flash"* ]]; then echo stm
    elif [[ "$l" == *"0x90000000"* ]]; then echo daisy
    else echo none; fi
}
wait_dfu() { # up to $1 seconds
    for _ in $(seq $(($1 * 5))); do [[ $(dfu_kind) != none ]] && return; sleep 0.2; done
}

# 'B' reboots into the bootloader the firmware came from, 'U' (bootloader builds only) into the
# STM32's. The port is found by the Seed's USB id (0483:5740), so nothing is sent to the
# touchscreen; without pyserial, only if there is exactly one port. SEED_PORT=/dev/... overrides.
pythons=("$root"/.venv/bin/python "$HOME"/.espressif/python_env/*/bin/python python3)
find_seed_port() {
    [[ -n "${SEED_PORT:-}" ]] && { echo "$SEED_PORT"; return; }
    local py
    for py in "${pythons[@]}"; do
        "$py" -c 'import serial.tools.list_ports as l
for p in l.comports():
    if p.vid == 0x0483 and p.pid == 0x5740: print(p.device); break' 2>/dev/null && return
    done
    shopt -s nullglob
    local ports=(/dev/cu.usbmodem* /dev/ttyACM*)
    [[ ${#ports[@]} -eq 1 ]] && echo "${ports[0]}"
    return 0
}
send_key() {
    local port=$1 key=$2 py
    # Through pyserial when there is one (a plain shell write to the port didn't always arrive); a
    # Seed that has locked up never reads it, so don't let the write hang.
    for py in "${pythons[@]}"; do
        "$py" -c 'import serial, sys, time
s = serial.Serial(sys.argv[1], 115200, timeout=0.5, write_timeout=1)
time.sleep(0.2)
s.write(sys.argv[2].encode()); s.flush()' "$port" "$key" 2>/dev/null && return
    done
    (printf '%s' "$key" > "$port") 2>/dev/null &
    local writer=$!
    sleep 2
    kill "$writer" 2>/dev/null || true
}

if [[ $(dfu_kind) == none ]]; then
    port=$(find_seed_port | head -1)
    if [[ -n "$port" ]]; then
        echo "Asking the Seed on $port to enter DFU..."
        if [[ $mode == boot ]]; then
            send_key "$port" B
            wait_dfu 6
        else
            send_key "$port" U # ignored except by a bootloader build
            wait_dfu 4
            port=$(find_seed_port | head -1)
            if [[ $(dfu_kind) == none && -n "$port" ]]; then
                send_key "$port" B
                wait_dfu 6
            fi
        fi
    fi
fi
if [[ $mode == internal && $(dfu_kind) == daisy ]]; then
    echo "The Daisy bootloader is waiting; this needs the STM32's own DFU instead."
    echo "Hold BOOT, tap RESET, release BOOT. Waiting..."
    until [[ $(dfu_kind) == stm ]]; do sleep 0.5; done
fi
if [[ $(dfu_kind) == none ]]; then
    echo "Put the Seed in DFU mode: hold BOOT, tap RESET, release BOOT. Waiting..."
    until [[ $(dfu_kind) != none ]]; do sleep 0.5; done
fi

stamp=$(date +%Y%m%d-%H%M%S)
backup=""
if [[ $(dfu_kind) == stm ]]; then
    backup="$work/backups/seed-flash-$stamp.bin"
    dfu-util -d 0483:df11 -a 0 -s 0x08000000:131072 -U "$backup" > "$work/backup.log" 2>&1 \
        || { cat "$work/backup.log"; echo "Backup failed; not flashing." >&2; exit 1; }
    echo "Backed up the Seed's internal flash to $backup"
fi

# dfu-util reports an error after a good flash (the STM32 resets on :leave before answering), so
# success is judged by the download line.
flash() { # address file
    { dfu-util -d 0483:df11 -a 0 -s "$1:leave" -D "$2" || true; } > "$work/flash.log" 2>&1
    grep -q 'File downloaded successfully' "$work/flash.log" || { echo "Flash failed; see $work/flash.log" >&2; exit 1; }
}

if [[ $mode == internal ]]; then
    flash 0x08000000 "$image"
    echo "Flashed $image. To undo: bash scripts/flash_boot.sh --restore $backup"
    exit 0
fi

if [[ $(dfu_kind) == stm ]]; then
    flash 0x08000000 "$boot_bin"
    echo "Installed the Daisy bootloader. To remove it and put the old firmware back:"
    echo "  bash scripts/flash_boot.sh --restore $backup"
    wait_dfu 10
fi
[[ $(dfu_kind) == daisy ]] || { echo "The Daisy bootloader did not answer; press RESET and run this again." >&2; exit 1; }
flash 0x90040000 "$image"
echo "Flashed $image. It starts 2 s after power-up (the bootloader's DFU window)."

# The names start with the time, so the last one is the newest.
previous=$(find "$flashed" -name '*.bin' | sort | tail -1)
if [[ -z "$previous" ]] || ! cmp -s "$image" "$previous"; then
    kept="$flashed/$stamp-$(basename "$image" | sed -E 's/^[0-9]{8}-[0-9]{6}-//')"
    cp "$image" "$kept"
    echo "Kept a copy in $kept"
    if [[ -n "$previous" ]]; then
        echo "To go back to the image flashed from here before it: bash scripts/flash_boot.sh $previous"
    fi
fi

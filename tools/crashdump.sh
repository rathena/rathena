#!/bin/sh
#
# Writes a readable report about a crash from a core file (Linux, needs gdb).
#
# Usage: tools/crashdump.sh <server binary> <core file> [report file]
#   e.g. tools/crashdump.sh ./map-server core log/map-server.crash.txt
#
# The report holds the backtrace of the thread that crashed and of all others, the registers and the instructions at
# the crash. The core file belongs to the binary that crashed: run this before you compile the servers again.
# athena-start calls this script when a server it watches has crashed.

BIN=$1
CORE=$2
OUT=$3

if [ -z "$BIN" ] || [ -z "$CORE" ]; then
	echo "Usage: $0 <server binary> <core file> [report file]" >&2
	exit 2
fi
if ! command -v gdb >/dev/null 2>&1; then
	echo "$0: gdb is not installed, cannot read $CORE" >&2
	exit 3
fi
for f in "$BIN" "$CORE"; do
	if [ ! -r "$f" ]; then
		echo "$0: cannot read $f" >&2
		exit 4
	fi
done
if [ -n "$OUT" ]; then
	exec >>"$OUT" 2>&1
fi

gdb --batch --nx \
	-ex "set pagination off" \
	-ex "set print pretty on" \
	-ex "set backtrace limit 256" \
	-ex "echo \n===== Backtrace of the crash =====\n" \
	-ex "bt" \
	-ex "echo \n===== Backtrace with variables =====\n" \
	-ex "bt full" \
	-ex "echo \n===== Registers and code =====\n" \
	-ex "info registers" \
	-ex "x/4i \$pc" \
	-ex "echo \n===== All threads =====\n" \
	-ex "thread apply all bt" \
	-ex "echo \n===== Libraries =====\n" \
	-ex "info sharedlibrary" \
	"$BIN" "$CORE"

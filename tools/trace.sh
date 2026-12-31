#!/bin/sh
#
# Takes a snapshot of a running server that hangs or uses too much CPU (Linux, needs gdb and/or perf).
#
# Usage: tools/trace.sh <login-server|char-server|map-server|web-server> [seconds]
#   seconds: how long perf samples the server (default 10, 0 = no perf)
#
# Files in log/:
#   <server>.<time>.gdb.txt   backtrace of all threads; gdb stops the server while it reads them
#   <server>.<time>.perf.txt  where the server spends its CPU time; the server keeps running
# Both need the rights to trace the server: run it as root, or as the server's user if the system allows it
# (kernel.yama.ptrace_scope, kernel.perf_event_paranoid).

SERVER=$1
SECS=${2:-10}

case $SERVER in
	login-server|char-server|map-server|web-server) ;;
	*) echo "Usage: $0 <login-server|char-server|map-server|web-server> [seconds]" >&2; exit 2;;
esac
case $SECS in
	*[!0-9]*) echo "$0: '$SECS' is not a number of seconds" >&2; exit 2;;
esac

cd "$(dirname "$0")/.." || exit 1
PID=
[ -r ".$SERVER.pid" ] && PID=$(pgrep -F ".$SERVER.pid")
# not started with athena-start
[ -z "$PID" ] && PID=$(pgrep -x "$SERVER")
if [ -z "$PID" ]; then
	echo "$0: $SERVER is not running" >&2
	exit 1
fi
if [ "$(echo "$PID" | wc -l)" -gt 1 ]; then
	echo "$0: more than one $SERVER is running and none was started with athena-start here" >&2
	exit 1
fi

mkdir -p log
BASE=log/$SERVER.$(date +%Y%m%d-%H%M%S)

if command -v gdb >/dev/null 2>&1; then
	if gdb --batch --nx -p "$PID" -ex "set pagination off" -ex "thread apply all bt full" > "$BASE.gdb.txt" 2>&1 && grep -q '^#0' "$BASE.gdb.txt"; then
		echo "Backtrace: $BASE.gdb.txt"
	else
		echo "gdb could not read the server, see $BASE.gdb.txt" >&2
	fi
else
	echo "gdb is not installed, no backtrace" >&2
fi

[ "$SECS" -eq 0 ] && exit 0
if command -v perf >/dev/null 2>&1; then
	if perf record -F 99 -g -o "$BASE.perf.data" -p "$PID" -- sleep "$SECS" > "$BASE.perf.txt" 2>&1; then
		perf report --stdio -i "$BASE.perf.data" > "$BASE.perf.txt" 2>/dev/null
		rm -f "$BASE.perf.data"
		echo "CPU profile: $BASE.perf.txt"
	else
		echo "perf could not sample the server, see $BASE.perf.txt" >&2
	fi
else
	echo "perf is not installed, no CPU profile" >&2
fi

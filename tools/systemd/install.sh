#!/bin/sh
#
# Installs or removes the systemd units of rAthena.
#
# Usage: tools/systemd/install.sh install [user]
#        tools/systemd/install.sh remove
#   user: the servers run as this user (default: the owner of the rAthena folder)
#
# Install only writes the units, it neither starts the servers nor makes them start at boot. See doc/systemd.md.

HERE=$(cd "$(dirname "$0")" && pwd)
RAPATH=$(cd "$HERE/../.." && pwd)
UNITDIR=/etc/systemd/system
SERVERS="rathena-login.service rathena-char.service rathena-map.service rathena-web.service"
UNITS="rathena.target $SERVERS"

if [ ! -w "$UNITDIR" ]; then
	echo "$0: cannot write to $UNITDIR, run this as root" >&2
	exit 1
fi

case $1 in
	install)
		RAUSER=${2:-$(stat -c %U "$RAPATH")}
		if ! id "$RAUSER" >/dev/null 2>&1; then
			echo "$0: there is no user '$RAUSER'" >&2
			exit 1
		fi
		case $RAPATH in
			*[!A-Za-z0-9/._-]*) echo "$0: the path '$RAPATH' has characters that a unit cannot hold" >&2; exit 1;;
		esac
		[ -e "$UNITDIR/rathena.target" ] || FIRST=yes
		for u in $UNITS; do
			sed -e "s|@PATH@|$RAPATH|g" -e "s|@USER@|$RAUSER|g" "$HERE/$u" > "$UNITDIR/$u" || exit 1
		done
		systemctl daemon-reload
		# The servers belong to rathena.target. A server that was disabled later stays disabled.
		if [ "$FIRST" ]; then systemctl --quiet enable $SERVERS || exit 1; fi
		echo "Installed for $RAPATH, the servers run as '$RAUSER'."
		echo "Start: systemctl start rathena.target    At boot: systemctl enable rathena.target"
	;;
	remove)
		systemctl disable --now rathena.target $SERVERS 2>/dev/null
		for u in $UNITS; do rm -f "$UNITDIR/$u"; done
		systemctl daemon-reload
		echo "Removed."
	;;
	*)
		echo "Usage: $0 { install [user] | remove }" >&2
		exit 2
	;;
esac

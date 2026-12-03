#!/usr/bin/env bash
# Make nest-ha the Nest's app at boot, in place of the stock nlclient. Run from the PC.
#
#   scripts/install.sh --dry-run   check and print what would change; change nothing
#   scripts/install.sh             install (or update: safe to run again)
#   scripts/install.sh --reboot    ... then reboot the Nest into nest-ha
#
# What it changes on the Nest:
#   /media/data/nest-ha/           nest-ha (the app), nest-ha-boot, nest-ha.monitrc,
#                                  nest-ha.env (MQTT settings from .env, mode 600)
#   /media/data/nest-ha/backup/rcS.orig   the original /etc/init.d/rcS (first install only)
#   /etc/init.d/rcS                one added line, before the Nest app starts (nestlabs start):
#       [ -f /media/data/nest-ha/nest-ha-boot ] && sh /media/data/nest-ha/nest-ha-boot hook # nest-ha
#   (/media/data is noexec: at each nest-ha boot the app is copied to /media/scratch/nest-ha/)
# Nothing else on / is modified; nlclient and its files stay as they are. On each boot
# nest-ha-boot decides between nest-ha and the stock app (see device/nest-ha-boot).
# Undo: scripts/uninstall.sh. See docs/boot.md.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/nest-ssh.sh"

DRY=0; REBOOT=0
for a in "$@"; do
    case "$a" in
        --dry-run|-n) DRY=1 ;;
        --reboot) REBOOT=1 ;;
        -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
        *) die "unknown option $a" ;;
    esac
done

BIN="$ROOT/app/build-arm/nest-ha"
BOOT="$ROOT/device/nest-ha-boot"
RULE="$ROOT/device/nest-ha.monitrc"
STUB="$ROOT/device/nestlabs-stub"
[ -f "$BIN" ] || die "no $BIN: run scripts/build-arm.sh first"
[ -f "$ROOT/.env" ] || die "no .env with the MQTT settings (copy .env.example)"
set -a; . "$ROOT/.env"; set +a
[ -n "${NEST_HA_HOST:-}" ] || die ".env has no NEST_HA_HOST"
# The Nest can't resolve .local names: give it the broker's address.
if printf '%s' "$NEST_HA_HOST" | grep -Eq '^[0-9]+(\.[0-9]+){3}$'; then
    HOST_IP=$NEST_HA_HOST
else
    HOST_IP=$( { python3 -c "import socket,sys; print(socket.gethostbyname(sys.argv[1]))" "$NEST_HA_HOST" ||
                 python -c "import socket,sys; print(socket.gethostbyname(sys.argv[1]))" "$NEST_HA_HOST"; } 2>/dev/null || true)
fi
[ -n "$HOST_IP" ] || die "can't resolve $NEST_HA_HOST"

say "Checking the Nest ($NEST over $SSH)..."
STATE=$(remote sh -s <<EOF | tr -d '\r'
test -x /nestlabs/sbin/nlclient && echo nlclient=yes || echo nlclient=no
grep -q '^\${INITDIR}/monit start' /etc/init.d/rcS && echo monitline=yes || echo monitline=no
grep -q '^\${INITDIR}/nestlabs start' /etc/init.d/rcS && echo nestline=yes || echo nestline=no
grep -q '$MARK\$' /etc/init.d/rcS && echo hook=yes || echo hook=no
awk -v l='$HOOK_LINE' '/^\\\$\\{INITDIR\\}\/nestlabs start/ { if (prev == l) f = 1 } { prev = \$0 } END { exit !f }' /etc/init.d/rcS && echo hookcur=yes || echo hookcur=no
test -e $NH/backup/rcS.orig && echo backup=yes || echo backup=no
test -e $NH/boot-stock && echo bootstock=yes || echo bootstock=no
df /media/data | awk 'NR==2 {print "free=" \$4}'
EOF
) || die "can't reach the Nest over ssh"
get() { printf '%s\n' "$STATE" | sed -n "s/^$1=//p"; }
[ "$(get nlclient)" = yes ] || die "this doesn't look like a Nest (no /nestlabs/sbin/nlclient)"
[ "$(get monitline)" = yes ] || die "/etc/init.d/rcS has no '\${INITDIR}/monit start' line: not touching it"
[ "$(get nestline)" = yes ] || die "/etc/init.d/rcS has no '$HOOK_BEFORE' line: not touching it"
[ "$(get free)" -gt 2000 ] || die "less than 2 MB free on /media/data"

say ""
say "Plan:"
say "  copy nest-ha ($(local_md5 "$BIN")), nest-ha-boot, nest-ha.monitrc, nestlabs-stub to $NH/"
say "  write $NH/nest-ha.env (MQTT broker $HOST_IP:${NEST_HA_PORT:-1883}, user from .env; mode 600)"
if [ "$(get backup)" = no ]; then say "  back up /etc/init.d/rcS to $NH/backup/rcS.orig"; fi
if [ "$(get hookcur)" = yes ]; then say "  /etc/init.d/rcS: hook line already there (unchanged)"
elif [ "$(get hook)" = yes ]; then say "  /etc/init.d/rcS: move/replace the old hook line, before '$HOOK_BEFORE':"; say "      $HOOK_LINE"
else say "  /etc/init.d/rcS: add before '$HOOK_BEFORE':"; say "      $HOOK_LINE"; fi
if [ "$(get bootstock)" = yes ]; then say "  remove $NH/boot-stock (nest-ha was switched off)"; fi
say "  then: $([ $REBOOT = 1 ] && echo 'reboot the Nest' || echo 'reboot the Nest yourself (or use --reboot) to start nest-ha')"
if [ "$DRY" = 1 ]; then say ""; say "Dry run: nothing changed."; exit 0; fi

say ""
remote "mkdir -p $NH/backup" || die "mkdir failed"
put "$BIN" "$NH/nest-ha.new" || die "copying nest-ha failed"
[ "$(remote_md5 "$NH/nest-ha.new")" = "$(local_md5 "$BIN")" ] || die "nest-ha copy is corrupt (md5 mismatch); nothing installed"
put "$BOOT" "$NH/nest-ha-boot.new" || die "copying nest-ha-boot failed"
[ "$(remote_md5 "$NH/nest-ha-boot.new")" = "$(local_md5 "$BOOT")" ] || die "nest-ha-boot copy is corrupt"
put "$RULE" "$NH/nest-ha.monitrc.new" || die "copying nest-ha.monitrc failed"
[ "$(remote_md5 "$NH/nest-ha.monitrc.new")" = "$(local_md5 "$RULE")" ] || die "nest-ha.monitrc copy is corrupt"
put "$STUB" "$NH/nestlabs-stub.new" || die "copying nestlabs-stub failed"
[ "$(remote_md5 "$NH/nestlabs-stub.new")" = "$(local_md5 "$STUB")" ] || die "nestlabs-stub copy is corrupt"
ENVTMP=$(mktemp)
trap 'rm -f "$ENVTMP"' EXIT
{
    echo "NEST_HA_HOST=$HOST_IP"
    echo "NEST_HA_PORT=${NEST_HA_PORT:-1883}"
    echo "NEST_HA_USER=${NEST_HA_USER:-}"
    echo "NEST_HA_PASS=${NEST_HA_PASS:-}"
    echo "NEST_HA_NODE_ID=${NEST_HA_NODE_ID:-nest_ha}"
} > "$ENVTMP"
put "$ENVTMP" "$NH/nest-ha.env.new" || die "copying nest-ha.env failed"
rm -f "$ENVTMP"

remote sh -s <<EOF || die "installing on the Nest failed (see above)"
set -e
cd $NH
for f in nest-ha nest-ha-boot nest-ha.monitrc nestlabs-stub nest-ha.env; do mv -f \$f.new \$f; done
sed -i 's/\r\$//' nest-ha-boot nest-ha.monitrc nestlabs-stub nest-ha.env
chmod 755 nest-ha nest-ha-boot nestlabs-stub
chmod 644 nest-ha.monitrc
chmod 600 nest-ha.env
[ -e backup/rcS.orig ] || cp -p /etc/init.d/rcS backup/rcS.orig
# (The Nest's BusyBox 1.19 grep has no -x or -c: awk does the exact match and the count.)
if ! awk -v l='$HOOK_LINE' '/^\\\$\\{INITDIR\\}\/nestlabs start/ { if (prev == l) f = 1 } { prev = \$0 } END { exit !f }' /etc/init.d/rcS; then
    grep -v '$MARK\$' /etc/init.d/rcS |
        awk -v hook='$HOOK_LINE' '/^\\\$\\{INITDIR\\}\/nestlabs start/ { print hook } { print }' > /etc/init.d/rcS.nest-ha
    sh -n /etc/init.d/rcS.nest-ha
    [ "\$(awk '/$MARK\$/ { n++ } END { print n + 0 }' /etc/init.d/rcS.nest-ha)" = 1 ]
    chmod 755 /etc/init.d/rcS.nest-ha
    mv -f /etc/init.d/rcS.nest-ha /etc/init.d/rcS
fi
rm -f boot-stock stock-once boot-tries update-pending update-trying
sync
echo "--- /etc/init.d/rcS (end)"; tail -6 /etc/init.d/rcS
EOF
say ""
say "Installed. On the next boot the Nest runs nest-ha."
say "Undo: scripts/uninstall.sh   (or on the Nest: touch $NH/boot-stock; reboot)"
if [ "$REBOOT" = 1 ]; then say "Rebooting the Nest..."; remote "sync; /sbin/reboot" || true; fi

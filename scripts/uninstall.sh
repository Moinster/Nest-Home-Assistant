#!/usr/bin/env bash
# Put the Nest back on its stock app at boot. Run from the PC.
#
#   scripts/uninstall.sh --dry-run   print what would change; change nothing
#   scripts/uninstall.sh             remove the rcS hook line (+ set boot-stock)
#   scripts/uninstall.sh --purge     ... and delete /media/data/nest-ha (app + MQTT settings)
#   scripts/uninstall.sh --reboot    ... then reboot into the stock app
#
# /etc/init.d/rcS gets back exactly the original (the backup is compared first; if it no
# longer matches, only our one line is removed). The Nest's settings file for nest-ha
# (/media/data/nest-ha.conf) is kept unless --purge.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/nest-ssh.sh"

DRY=0; PURGE=0; REBOOT=0
for a in "$@"; do
    case "$a" in
        --dry-run|-n) DRY=1 ;;
        --purge) PURGE=1 ;;
        --reboot) REBOOT=1 ;;
        -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
        *) die "unknown option $a" ;;
    esac
done

say "Checking the Nest ($NEST over $SSH)..."
STATE=$(remote sh -s <<EOF | tr -d '\r'
grep -q '$MARK\$' /etc/init.d/rcS && echo hook=yes || echo hook=no
test -e $NH/backup/rcS.orig && echo backup=yes || echo backup=no
if [ -e $NH/backup/rcS.orig ] && grep -v '$MARK\$' /etc/init.d/rcS | cmp -s - $NH/backup/rcS.orig; then echo same=yes; else echo same=no; fi
test -d $NH && echo dir=yes || echo dir=no
EOF
) || die "can't reach the Nest over ssh"
get() { printf '%s\n' "$STATE" | sed -n "s/^$1=//p"; }

say ""
say "Plan:"
if [ "$(get hook)" = no ]; then say "  /etc/init.d/rcS: no hook line (unchanged)"
elif [ "$(get same)" = yes ]; then say "  /etc/init.d/rcS: restore $NH/backup/rcS.orig (identical apart from our line)"
else say "  /etc/init.d/rcS: remove the line ending in '$MARK'"; fi
if [ "$PURGE" = 1 ]; then say "  delete $NH (app, boot script, MQTT settings, backup)"
elif [ "$(get dir)" = yes ]; then say "  touch $NH/boot-stock (so even a stray hook boots stock)"; fi
say "  then: $([ $REBOOT = 1 ] && echo 'reboot the Nest' || echo 'reboot the Nest yourself (or --reboot): the current boot keeps running nest-ha')"
if [ "$DRY" = 1 ]; then say ""; say "Dry run: nothing changed."; exit 0; fi

remote sh -s <<EOF || die "uninstall on the Nest failed (see above)"
set -e
if grep -q '$MARK\$' /etc/init.d/rcS; then
    if [ -e $NH/backup/rcS.orig ] && grep -v '$MARK\$' /etc/init.d/rcS | cmp -s - $NH/backup/rcS.orig; then
        cp -p $NH/backup/rcS.orig /etc/init.d/rcS.stock
    else
        grep -v '$MARK\$' /etc/init.d/rcS > /etc/init.d/rcS.stock
        chmod 755 /etc/init.d/rcS.stock
    fi
    sh -n /etc/init.d/rcS.stock
    mv -f /etc/init.d/rcS.stock /etc/init.d/rcS
fi
if [ "$PURGE" = 1 ]; then rm -rf $NH; elif [ -d $NH ]; then echo "uninstalled" > $NH/boot-stock; fi
sync
grep -q '$MARK\$' /etc/init.d/rcS && { echo "hook line still there"; exit 1; } || true
echo "--- /etc/init.d/rcS (end)"; tail -4 /etc/init.d/rcS
EOF
say ""
say "Uninstalled: the Nest boots its stock app from the next boot."
if [ "$REBOOT" = 1 ]; then say "Rebooting the Nest..."; remote "sync; /sbin/reboot" || true; fi

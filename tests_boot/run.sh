#!/bin/sh
# Tests for the boot install (scripts/install.sh, uninstall.sh, device/nest-ha-boot) on a
# fake Nest: a throwaway Alpine container with a stock-like /etc/init.d/rcS, monit rule
# and /media/data, and an "ssh" that runs the command locally. Nothing touches a real Nest.
#   scripts/test-boot.sh
set -u
FAIL=0; PASS=0
ok() { PASS=$((PASS + 1)); }
bad() { FAIL=$((FAIL + 1)); echo "FAIL: $*"; }
check() { if eval "$1"; then ok; else bad "$2"; fi; }

# --- a fake Nest -------------------------------------------------------------------------
mkdir -p /etc/init.d /etc/monit.d /nestlabs/sbin /media/data /work
cat > /etc/init.d/rcS <<'EOF'
#!/bin/sh
# stock-like rcS (synthetic)
. /etc/init.d/functions
${INITDIR}/networking start
${INITDIR}/sshd start
${INITDIR}/nestlabs start
${INITDIR}/monit start
/bin/dropbear
EOF
chmod 755 /etc/init.d/rcS
cp /etc/init.d/rcS /tmp/rcS.stock
printf 'check process nlclient matching /nestlabs/sbin/nlclient\n' > /etc/monit.d/nlclient.monitrc
printf '#!/bin/sh\n' > /nestlabs/sbin/nlclient && chmod 755 /nestlabs/sbin/nlclient

# "ssh": drop the options and the host, run the rest here.
cat > /usr/local/bin/fakessh <<'EOF'
#!/bin/sh
while [ $# -gt 0 ]; do case "$1" in -o) shift 2 ;; -*) shift ;; *) shift; break ;; esac; done
exec sh -c "$*"
EOF
chmod 755 /usr/local/bin/fakessh

# A copy of the repo bits with a fake .env (no real credentials in here).
cp -r /src/scripts /src/device /work/
mkdir -p /work/app/build-arm
printf 'fake nest-ha binary\n' > /work/app/build-arm/nest-ha
printf 'NEST_HA_HOST=10.0.0.5\nNEST_HA_PORT=1883\nNEST_HA_USER=u\nNEST_HA_PASS=secret-pass\n' > /work/.env
export SSH=fakessh NEST=fake

# --- install ------------------------------------------------------------------------------
out=$(bash /work/scripts/install.sh --dry-run 2>&1)
check '[ $? -eq 0 ]' "dry run fails: $out"
check 'cmp -s /etc/init.d/rcS /tmp/rcS.stock' "dry run changed rcS"
check '[ ! -e /media/data/nest-ha ]' "dry run created files"
check 'printf "%s" "$out" | grep -q "add before"' "dry run doesn't show the rcS change"
check '! printf "%s" "$out" | grep -q secret-pass' "dry run prints the MQTT password"

out=$(bash /work/scripts/install.sh 2>&1); rc=$?
check '[ $rc -eq 0 ]' "install fails: $out"
check '[ "$(grep -c "# nest-ha$" /etc/init.d/rcS)" = 1 ]' "hook line not added once"
check 'grep -B1 "^\${INITDIR}/nestlabs start" /etc/init.d/rcS | head -1 | grep -q "nest-ha-boot hook"' \
      "hook not right before nestlabs start (it would let nlclient start first)"
check '[ -f /media/data/nest-ha/nestlabs-stub ]' "nestlabs stand-in not installed"
check 'grep -qxF "[ -f /media/data/nest-ha/nest-ha-boot ] && sh /media/data/nest-ha/nest-ha-boot hook # nest-ha" /etc/init.d/rcS'       "hook line isn't the sh one (/media/data is noexec)"
check 'sh -n /etc/init.d/rcS' "rcS no longer parses"
check '[ -x /etc/init.d/rcS ]' "rcS lost its exec bit"
check 'cmp -s /media/data/nest-ha/backup/rcS.orig /tmp/rcS.stock' "rcS backup isn't the original"
check '[ -x /media/data/nest-ha/nest-ha ] && [ -x /media/data/nest-ha/nest-ha-boot ]' "files not installed/executable"
check 'grep -q "NEST_HA_HOST=10.0.0.5" /media/data/nest-ha/nest-ha.env' "env file missing the host"
check '[ "$(stat -c %a /media/data/nest-ha/nest-ha.env)" = 600 ]' "env file not mode 600"
check 'cmp -s /etc/monit.d/nlclient.monitrc /dev/stdin <<X
check process nlclient matching /nestlabs/sbin/nlclient
X' "stock monit rule was modified"

bash /work/scripts/install.sh > /dev/null 2>&1
check '[ $? -eq 0 ] && [ "$(grep -c "# nest-ha$" /etc/init.d/rcS)" = 1 ]' "install isn't idempotent"
check 'cmp -s /media/data/nest-ha/backup/rcS.orig /tmp/rcS.stock' "second install overwrote the backup"

# --- the boot hook ------------------------------------------------------------------------
NH=/media/data/nest-ha
export NH_MOUNT="echo MOUNT" NH_LOGGER=true NH_REBOOT="echo REBOOT"
boot() { sh $NH/nest-ha-boot "$@" 2>&1; }

out=$(boot hook)
check 'printf "%s" "$out" | grep -q "MOUNT -o bind $NH/nest-ha.monitrc /etc/monit.d/nlclient.monitrc"' "hook doesn't bind-mount the rule: $out"
check 'printf "%s" "$out" | grep -q "MOUNT -o bind /media/scratch/nest-ha/nestlabs /etc/init.d/nestlabs"' \
      "hook doesn't put the stand-in over /etc/init.d/nestlabs: $out"
check '[ -x /media/scratch/nest-ha/nestlabs ]' "stand-in not copied to /media/scratch"
check 'sh /media/scratch/nest-ha/nestlabs start; [ $? -eq 0 ]' "stand-in start isn't a no-op"
check 'sh /media/scratch/nest-ha/nestlabs bogus >/dev/null; [ $? -eq 1 ]' "stand-in accepts unknown commands"
check 'grep -q "stop|monit_stop|kill) exec /bin/sh" /media/scratch/nest-ha/nestlabs' "stand-in stop doesn't stop nest-ha"
check '[ "$(cat $NH/boot-tries)" = 1 ]' "boot counter not 1"
check 'cmp -s $NH/nest-ha /media/scratch/nest-ha/nest-ha && [ -x /media/scratch/nest-ha/nest-ha ]' "app not copied to /media/scratch"
check 'grep -q "^check process nest-ha matching \"\^/media/scratch/nest-ha/nest-ha --backend\"" $NH/nest-ha.monitrc' "monit rule doesn't match the scratch copy"
check '! grep -q "program = \"/media/data" $NH/nest-ha.monitrc' "monit rule execs from noexec /media/data"

echo test > $NH/boot-stock
out=$(boot hook)
check '! printf "%s" "$out" | grep -q MOUNT && printf "%s" "$out" | grep -q "boot-stock is set"' "boot-stock ignored: $out"
rm -f $NH/boot-stock

touch $NH/stock-once
out=$(boot hook)
check '! printf "%s" "$out" | grep -q MOUNT && [ ! -e $NH/stock-once ]' "stock-once not honoured/removed: $out"

echo 3 > $NH/boot-tries
out=$(boot hook)
check '! printf "%s" "$out" | grep -q MOUNT && [ -e $NH/boot-stock ] && [ ! -e $NH/boot-tries ]' \
      "3 failed boots don't switch to stock: $out"
rm -f $NH/boot-stock

out=$(boot fallback)
check 'printf "%s" "$out" | grep -q REBOOT && [ -e $NH/stock-once ]' "fallback doesn't mark stock-once + reboot"
rm -f $NH/stock-once

# Ring clicked 3 times in the boot window: a stand-in app answers --boot-window with 0.
cp $NH/nest-ha $NH/nest-ha.real
printf '#!/bin/sh\n[ "$1" = --boot-window ] && exit 0\nexit 1\n' > $NH/nest-ha
rm -f $NH/boot-tries
out=$(boot hook)
check '! printf "%s" "$out" | grep -q MOUNT && printf "%s" "$out" | grep -q "clicked 3 times"' \
      "clicks in the boot window don't pick the stock app: $out"
check '[ ! -e $NH/boot-stock ] && [ ! -e $NH/boot-tries ]' "boot-window choice isn't for this boot only"
printf '#!/bin/sh\n[ "$1" = --boot-window ] && exit 1\nexit 1\n' > $NH/nest-ha
out=$(boot hook)
check 'printf "%s" "$out" | grep -q MOUNT' "no clicks, yet no nest-ha boot: $out"
mv -f $NH/nest-ha.real $NH/nest-ha

mv $NH/nest-ha $NH/nest-ha.x
out=$(boot hook)
check '! printf "%s" "$out" | grep -q MOUNT' "hook mounts without the app"
mv $NH/nest-ha.x $NH/nest-ha

check 'boot bogus >/dev/null 2>&1; [ $? -eq 2 ]' "unknown command doesn't fail"

# --- start / restart / updates from HA (rollback) -----------------------------------------
export NH_PIDFILE=/tmp/nest-ha.pid NH_LOGFILE=/tmp/nest-ha.log NH_LOCK=/tmp/nest-ha-boot.lock
export NH_MONIT_WAIT_S=1   # no monit here: restart starts it itself after 1 s
cp $NH/nest-ha /tmp/nest-ha.orig
# A stand-in app (not exec'ed away, so its command line names it like the real one).
app() { printf '#!/bin/sh\n# build %s\ntrap "exit 0" TERM\nsleep 300 &\nwait\n' "$1" > "$2"; }
gone() { [ ! -e /proc/$1 ] || grep -q '^[0-9]* ([^)]*) Z' /proc/$1/stat; }
pid() { cat /tmp/nest-ha.pid 2>/dev/null; }
alive() { p=$(pid); [ -n "$p" ] && ! gone "$p"; }
app old $NH/nest-ha
rm -f $NH/boot-tries
boot start >/dev/null
check 'alive' "start didn't start the app"
p1=$(pid)
out=$(boot start)
check '[ "$(pid)" = "$p1" ] && printf "%s" "$out" | grep -q "already running"' "start runs a second copy: $out"
boot restart >/dev/null
check 'alive && [ "$(pid)" != "$p1" ]' "restart didn't start a new process"
check 'gone $p1' "restart left the old process running"

# An update staged by the app: new build in place, old kept, update-pending.
cp $NH/nest-ha $NH/nest-ha.prev
app new $NH/nest-ha
echo 0.9.0 > $NH/update-pending
boot restart >/dev/null
check 'alive && grep -q "build new" /media/scratch/nest-ha/nest-ha' "restart didn't run the new build"
check '[ -e $NH/update-trying ]' "first start of an update doesn't set update-trying"
# ... it confirms itself (the app removes both markers): nothing is rolled back.
rm -f $NH/update-pending $NH/update-trying
out=$(boot update-timeout)
check 'grep -q "build new" $NH/nest-ha && [ ! -e $NH/update-result ]' "a confirmed update was rolled back"

# It died before confirming: the next start puts the old build back.
cp $NH/nest-ha /tmp/new; app old $NH/nest-ha.prev; cp /tmp/new $NH/nest-ha
echo 0.9.0 > $NH/update-pending; : > $NH/update-trying
boot stop >/dev/null
boot start >/dev/null
check 'grep -q "build old" $NH/nest-ha && grep -q "build old" /media/scratch/nest-ha/nest-ha && alive' \
      "a crashed update isn't rolled back on the next start"
check '[ ! -e $NH/update-pending ] && [ ! -e $NH/update-trying ] && [ ! -e $NH/nest-ha.prev ]' "markers left after rollback"
check 'grep -q "rolled back from 0.9.0: it stopped before connecting" $NH/update-result' "no rollback reason: $(cat $NH/update-result 2>&1)"
rm -f $NH/update-result

# It never connects: the timer rolls it back.
cp $NH/nest-ha $NH/nest-ha.prev; app new $NH/nest-ha
echo 0.9.1 > $NH/update-pending
NH_UPDATE_WAIT_S=1 boot restart >/dev/null
check 'grep -q "build new" /media/scratch/nest-ha/nest-ha' "timer test: new build not started"
i=0; while [ -e $NH/update-pending ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
i=0; while ! grep -q "build old" /media/scratch/nest-ha/nest-ha 2>/dev/null && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
sleep 0.5
check 'grep -q "build old" $NH/nest-ha && grep -q "build old" /media/scratch/nest-ha/nest-ha && alive' \
      "the timer didn't roll back an update that never connected"
check 'grep -q "rolled back from 0.9.1: it didn.t connect" $NH/update-result' "no timeout reason: $(cat $NH/update-result 2>&1)"
out=$(boot status)
check 'printf "%s" "$out" | grep -q "update-result: rolled back"' "status doesn't show the update result: $out"
rm -f $NH/update-result
boot stop >/dev/null
check '! alive' "stop didn't stop the app"
pkill sleep 2>/dev/null
cp /tmp/nest-ha.orig $NH/nest-ha

# --- uninstall ----------------------------------------------------------------------------
out=$(bash /work/scripts/uninstall.sh --dry-run 2>&1)
check '[ $? -eq 0 ] && grep -q "# nest-ha$" /etc/init.d/rcS' "uninstall dry run changed something: $out"
out=$(bash /work/scripts/uninstall.sh 2>&1)
check '[ $? -eq 0 ]' "uninstall fails: $out"
check 'cmp -s /etc/init.d/rcS /tmp/rcS.stock' "rcS not restored exactly"
check '[ -e $NH/boot-stock ]' "uninstall doesn't set boot-stock"
out=$(bash /work/scripts/uninstall.sh --purge 2>&1)
check '[ $? -eq 0 ] && [ ! -e $NH ] && cmp -s /etc/init.d/rcS /tmp/rcS.stock' "purge failed: $out"

# An older install's hook line is replaced, not duplicated.
bash /work/scripts/install.sh > /dev/null 2>&1
sed -i 's|^\[ -f .*# nest-ha$|[ -x /media/data/nest-ha/nest-ha-boot ] \&\& /media/data/nest-ha/nest-ha-boot hook # nest-ha|' /etc/init.d/rcS
out=$(bash /work/scripts/install.sh 2>&1)
check 'printf "%s" "$out" | grep -q "move/replace the old hook line"' "old hook line not reported: $out"
check '[ "$(grep -c "# nest-ha$" /etc/init.d/rcS)" = 1 ] && grep -q "&& sh /media/data" /etc/init.d/rcS' "old hook line not replaced"
# The real Nest's state after the first install: the right line, but before monit start.
grep -v '# nest-ha$' /etc/init.d/rcS | awk '/^\$\{INITDIR\}\/monit start/ { print "[ -f /media/data/nest-ha/nest-ha-boot ] \&\& sh /media/data/nest-ha/nest-ha-boot hook # nest-ha" } { print }' > /tmp/rcS.x
sed -i 's/\\&/\&/' /tmp/rcS.x; cp /tmp/rcS.x /etc/init.d/rcS
check 'grep -B1 "^\${INITDIR}/monit start" /etc/init.d/rcS | head -1 | grep -q "nest-ha-boot hook"' "test setup: line not before monit"
out=$(bash /work/scripts/install.sh 2>&1)
check 'printf "%s" "$out" | grep -q "move/replace"' "misplaced hook line not reported: $out"
check '[ "$(grep -c "# nest-ha$" /etc/init.d/rcS)" = 1 ] && grep -B1 "^\${INITDIR}/nestlabs start" /etc/init.d/rcS | head -1 | grep -q "nest-ha-boot hook"' \
      "misplaced hook line not moved before nestlabs start"
bash /work/scripts/uninstall.sh > /dev/null 2>&1
check 'cmp -s /etc/init.d/rcS /tmp/rcS.stock' "rcS not restored after the upgrade"

# rcS changed by someone else after install: only our line is removed.
bash /work/scripts/install.sh > /dev/null 2>&1
echo '# a later change' >> /etc/init.d/rcS
bash /work/scripts/uninstall.sh > /dev/null 2>&1
check '! grep -q "# nest-ha$" /etc/init.d/rcS && grep -q "a later change" /etc/init.d/rcS' "uninstall broke a changed rcS"

# --- no two copies (2026-12-03: monit and an update restart both started one) --------------
count() { n=0; for d in /proc/[0-9]*; do tr '\0' ' ' < $d/cmdline 2>/dev/null | grep -q "^/bin/sh /media/scratch/nest-ha/nest-ha --backend" && n=$((n + 1)); done; echo $n; }
app old $NH/nest-ha; rm -f $NH/update-* $NH/nest-ha.prev
# Two starts at once (monit + something else): one copy.
boot start >/dev/null & boot start >/dev/null & wait
check '[ "$(count)" = 1 ]' "two simultaneous starts ran $(count) copies"
# A copy the pidfile doesn't know about (the old race): start sees it, stop stops both.
nohup /media/scratch/nest-ha/nest-ha --backend nest > /dev/null 2>&1 &
sleep 0.3
check '[ "$(count)" = 2 ]' "test setup: second copy not running"
out=$(boot start)
check '[ "$(count)" = 2 ] && printf "%s" "$out" | grep -q "already running"' "start ran a third copy: $out"
boot stop >/dev/null
check '[ "$(count)" = 0 ]' "stop left $(count) copies running"
# The update flow now: the app stages the build and exits; monit's start runs the new
# build. A start racing with it (the old restart) must neither run a second copy nor roll
# the fresh update back.
cp $NH/nest-ha $NH/nest-ha.prev; app new $NH/nest-ha; echo 0.9.2 > $NH/update-pending
boot start >/dev/null & boot start >/dev/null & wait
check '[ "$(count)" = 1 ] && grep -q "build new" /media/scratch/nest-ha/nest-ha' "racing starts during an update: $(count) copies"
check '[ -e $NH/update-pending ] && [ -e $NH/update-trying ] && [ ! -e $NH/update-result ]' \
      "racing starts rolled back a fresh update: $(cat $NH/update-result 2>&1)"
rm -f $NH/update-pending $NH/update-trying $NH/nest-ha.prev     # (it confirmed itself)
boot stop >/dev/null
# A lock left by a start that died is taken over.
mkdir -p /tmp/nest-ha-boot.lock && echo 99999 > /tmp/nest-ha-boot.lock/pid
out=$(boot start)
check '[ "$(count)" = 1 ] && [ ! -e /tmp/nest-ha-boot.lock ]' "stale lock blocks start: $out"
boot stop >/dev/null
cp /tmp/nest-ha.orig $NH/nest-ha
pkill sleep 2>/dev/null

# --- install --release: a published build instead of this checkout's ----------------------
W=/tmp/fakeweb
mkdir -p $W/repo/releases/download/v9.9.9 $W/raw/v9.9.9/device
printf '\177ELF fake release build\n' > $W/repo/releases/download/v9.9.9/nest-ha
sha256sum $W/repo/releases/download/v9.9.9/nest-ha | sed 's|  .*|  dist/nest-ha|' > $W/repo/releases/download/v9.9.9/nest-ha.sha256
for f in nest-ha-boot nest-ha.monitrc nestlabs-stub; do cp /src/device/$f $W/raw/v9.9.9/device/$f; done
echo '# from the release' >> $W/raw/v9.9.9/device/nest-ha-boot
cat > /usr/local/bin/fakecurl <<'X'
#!/bin/sh
out=""; url=""
while [ $# -gt 0 ]; do case "$1" in -o|-w) [ "$1" = -o ] && out=$2; shift 2 ;; -*) shift ;; *) url=$1; shift ;; esac; done
case "$url" in */releases/latest) printf 'https://example.invalid/releases/tag/v9.9.9'; exit 0 ;; esac
f=/tmp/fakeweb/${url#http://}
[ -f "$f" ] || exit 22
cp "$f" "$out"
X
chmod 755 /usr/local/bin/fakecurl
export CURL=fakecurl NEST_HA_REPO=http://repo NEST_HA_RAW=http://raw
out=$(bash /work/scripts/install.sh --release v9.9.9 --dry-run 2>&1)
check '[ $? -eq 0 ] && printf "%s" "$out" | grep -q "from release v9.9.9"' "release dry run: $out"
out=$(bash /work/scripts/install.sh --release latest 2>&1); rc=$?
check '[ $rc -eq 0 ]' "release install fails: $out"
check 'cmp -s $NH/nest-ha $W/repo/releases/download/v9.9.9/nest-ha' "release build not installed"
check 'grep -q "# from the release" $NH/nest-ha-boot' "boot script not taken from the release tag"
cp $NH/nest-ha /tmp/installed
printf 'tampered' >> $W/repo/releases/download/v9.9.9/nest-ha
out=$(bash /work/scripts/install.sh --release v9.9.9 2>&1); rc=$?
check '[ $rc -ne 0 ] && printf "%s" "$out" | grep -q "sha256" && cmp -s $NH/nest-ha /tmp/installed' \
      "a build that fails its sha256 was installed: $out"
out=$(bash /work/scripts/install.sh --release v1.0.0 2>&1)
check '[ $? -ne 0 ] && printf "%s" "$out" | grep -q "does the release exist"' "missing release: $out"
out=$(bash /work/scripts/install.sh --release 'v1;reboot' 2>&1)
check '[ $? -ne 0 ] && printf "%s" "$out" | grep -q "not a release tag"' "bad tag accepted: $out"
unset CURL NEST_HA_REPO NEST_HA_RAW

echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]

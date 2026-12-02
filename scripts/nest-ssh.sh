# Shared helpers for install.sh / uninstall.sh (sourced). Talks to the Nest over the ssh
# alias in ~/.ssh/config ($NEST, default "nest"); never asks for or stores a password.

NEST=${NEST:-nest}
if [ -z "${SSH:-}" ]; then
    # Git Bash's ssh can't read a config written for Windows OpenSSH (legacy key types).
    if ! ssh -G "$NEST" >/dev/null 2>&1 && [ -x /c/Windows/System32/OpenSSH/ssh.exe ]; then
        SSH=/c/Windows/System32/OpenSSH/ssh.exe
    else
        SSH=ssh
    fi
fi
NH=/media/data/nest-ha
MARK='# nest-ha'
# /media/data is noexec: run the script through sh (a direct exec fails, and boot stays stock).
# It goes right before the Nest app's start step, so the hook runs before nlclient could start.
HOOK_BEFORE='${INITDIR}/nestlabs start'
HOOK_LINE="[ -f $NH/nest-ha-boot ] && sh $NH/nest-ha-boot hook $MARK"

say() { printf '%s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

# Run a command (or a script on stdin with "sh -s") on the Nest; its Wi-Fi naps, so retry.
remote() {
    local i
    for i in 1 2 3 4 5 6 7 8; do
        if "$SSH" -o ConnectTimeout=10 "$NEST" "$@"; then return 0; fi
        [ "$i" -lt 8 ] && sleep 3
    done
    return 1
}

# Copy a local file to the Nest (binary-safe), retrying.
put() {
    local src=$1 dst=$2 i
    for i in 1 2 3 4 5 6 7 8; do
        if "$SSH" -o ConnectTimeout=10 "$NEST" "cat > '$dst'" < "$src"; then return 0; fi
        sleep 3
    done
    return 1
}

local_md5() { md5sum "$1" | cut -c1-32; }
remote_md5() { remote "md5sum '$1' 2>/dev/null | cut -c1-32" | tr -d '\r'; }

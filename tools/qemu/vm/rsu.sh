#!/bin/bash
# run a shell script (stdin or args) as root on the bedwatch QSTI VM.
# After qsti_close_doors.sh, qnxuser has no sudo and root's password is locked
# ("*"), so root is reached by SSH key only (root@ with BW_VM_KEY, which the
# lockdown copied into root's authorized_keys). Before the lockdown (fresh image)
# root key login is refused by the image's sshd, so fall back to qnxuser's sudo.
. "$(dirname "$0")/ward-env.sh"
d=$(dirname "$0")
if [ $# -gt 0 ]; then body="$*"; else body=$(cat); fi
if ssh -q -i "$BW_VM_KEY" -p "$BW_VM_PORT" "${BW_SSH_OPTS[@]}" -o BatchMode=yes -o ConnectTimeout=10 root@127.0.0.1 true </dev/null 2>/dev/null; then  # </dev/null: keep stdin for the real command
    exec ssh -q -i "$BW_VM_KEY" -p "$BW_VM_PORT" "${BW_SSH_OPTS[@]}" -o BatchMode=yes root@127.0.0.1 "sh -c $(printf '%q' "$body")"
fi
exec "$d/ward-login.sh" "echo qnxuser | sudo -S -p '' true && sudo sh -c $(printf '%q' "$body")"

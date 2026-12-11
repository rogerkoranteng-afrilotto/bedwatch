#!/bin/bash
# ward-login.sh [cmd...] -> qnxuser on the bedwatch QSTI VM (BW_VM_PORT, BW_VM_KEY; see ward-env.sh)
. "$(dirname "$0")/ward-env.sh"
exec ssh -q -i "$BW_VM_KEY" -p "$BW_VM_PORT" "${BW_SSH_OPTS[@]}" -o ConnectTimeout=10 qnxuser@127.0.0.1 "$@"

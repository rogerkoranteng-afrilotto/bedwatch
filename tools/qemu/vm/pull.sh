#!/bin/bash
# pull.sh <remote-glob> <local-dir>   (BW_VM_PORT, BW_VM_KEY; see ward-env.sh)
. "$(dirname "$0")/ward-env.sh"
exec scp -q -i "$BW_VM_KEY" -P "$BW_VM_PORT" "${BW_SSH_OPTS[@]}" "qnxuser@127.0.0.1:$1" "$2"

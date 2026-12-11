# Shared settings for the bedwatch QSTI VM helpers. Override any of them in the environment.
#   BW_VM_DIR   VM dir holding qsti-overlay.qcow2, serial.sock, qemu.pid   (default ~/ward-vm)
#   BW_QSTI     extracted QSTI output dir (ifs.bin, options, disk-qemu.vmdk)
#               (default ~/ward-vm/qsti/qemu/output, as made by extract-qsti.py ~/ward-vm/qsti)
#   BW_VM_PORT  host port forwarded to the VM's sshd                        (default 5555)
#   BW_VM_KEY   ssh private key installed for qnxuser by serial-key.py      (default ~/ward-vm/ward_key)
BW_VM_DIR=${BW_VM_DIR:-$HOME/ward-vm}
BW_QSTI=${BW_QSTI:-$HOME/ward-vm/qsti/qemu/output}
BW_VM_PORT=${BW_VM_PORT:-5555}
BW_VM_KEY=${BW_VM_KEY:-$HOME/ward-vm/ward_key}
BW_SSH_OPTS=(-o IdentitiesOnly=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR)

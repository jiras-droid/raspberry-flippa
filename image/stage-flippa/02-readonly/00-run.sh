#!/bin/bash -e
# Read-only root (overlayroot, RAM upper layer) + persistent /data +
# read-only /recovery. Partitions 3 and 4 are added by finalize-image.sh.

install -d "${ROOTFS_DIR}/data" "${ROOTFS_DIR}/recovery"

cat >> "${ROOTFS_DIR}/etc/fstab" <<EOF
LABEL=recovery  /recovery  ext4  ro,noatime,nofail                   0  2
LABEL=data      /data      ext4  defaults,noatime,commit=30          0  2
# Wi-Fi profiles live on /data so they survive the read-only root
/data/config/system-connections /etc/NetworkManager/system-connections none bind,nofail,x-systemd.requires-mounts-for=/data 0 0
EOF

# overlayroot: do not overlay /data, /recovery, /boot/firmware
echo 'overlayroot="tmpfs:recurse=0"' > "${ROOTFS_DIR}/etc/overlayroot.local.conf"

# journald in RAM only, capped (1 GB board)
install -d "${ROOTFS_DIR}/etc/systemd/journald.conf.d"
cat > "${ROOTFS_DIR}/etc/systemd/journald.conf.d/flippa.conf" <<EOF
[Journal]
Storage=volatile
RuntimeMaxUse=16M
EOF

# kernel command line: overlay root, quiet boot, no serial console (UART is
# for modules), kernel messages on tty3 so tty1 is the flippa UI, no resize
# of the root partition (partitions 3/4 follow it).
CMD="${ROOTFS_DIR}/boot/firmware/cmdline.txt"
sed -i -e 's/ resize//' -e 's/console=serial0,115200 //' -e 's/console=tty1/console=tty3/' "$CMD"
sed -i -e 's/$/ overlayroot=tmpfs:recurse=0 quiet loglevel=3 logo.nologo vt.global_cursor_default=0 consoleblank=0/' "$CMD"
tr -s ' ' < "$CMD" | tr -d '\n' > "$CMD.new" && echo >> "$CMD.new" && mv "$CMD.new" "$CMD"

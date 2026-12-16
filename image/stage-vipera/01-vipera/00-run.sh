#!/bin/bash -e

cp -a files/payload/. "${ROOTFS_DIR}/"

install -m 755 files/vipera-firstboot   "${ROOTFS_DIR}/usr/sbin/vipera-firstboot"
install -m 755 files/vipera-recovery    "${ROOTFS_DIR}/usr/sbin/vipera-recovery"
install -m 644 files/vipera-firstboot.service "${ROOTFS_DIR}/etc/systemd/system/"
install -D -m 644 files/dnsmasq-vipera.conf "${ROOTFS_DIR}/etc/NetworkManager/dnsmasq-shared.d/vipera.conf"
install -m 644 files/modules-load.conf  "${ROOTFS_DIR}/etc/modules-load.d/vipera.conf"
install -d "${ROOTFS_DIR}/etc/vipera"
cat > "${ROOTFS_DIR}/etc/vipera/image.env" <<EOF
VIPERA_USER=${FIRST_USER_NAME}
VIPERA_IMAGE_DATE=$(date -u +%Y-%m-%d)
EOF

cat files/config.txt.vipera >> "${ROOTFS_DIR}/boot/firmware/config.txt"

on_chroot <<- EOF
	systemctl enable vipera.service vipera-firstboot.service
	systemctl mask getty@tty1.service
	systemctl mask userconfig.service rpi-resize.service 2>/dev/null || true
	systemctl mask apt-daily.timer apt-daily-upgrade.timer man-db.timer 2>/dev/null || true
	systemctl set-default multi-user.target
EOF

cat > "${ROOTFS_DIR}/etc/sudoers.d/010_vipera" <<EOF
${FIRST_USER_NAME} ALL=(root) NOPASSWD: /usr/sbin/vipera-recovery, /usr/bin/systemctl restart vipera, /usr/bin/systemctl reload vipera
EOF
chmod 440 "${ROOTFS_DIR}/etc/sudoers.d/010_vipera"

on_chroot <<- EOF
	groupadd -f -r vipera
	adduser ${FIRST_USER_NAME} vipera
EOF
mkdir -p "${ROOTFS_DIR}/etc/systemd/system/vipera.service.d"
cat > "${ROOTFS_DIR}/etc/systemd/system/vipera.service.d/10-socket-group.conf" <<EOF
[Service]
RuntimeDirectoryMode=0750
Group=vipera
UMask=0007
EOF

#!/bin/bash -e
# Install the flippa core (cross-compiled by build-image.sh into files/payload),
# helper scripts and units; boot straight into flippa on tty1.

# core binaries, headers, config, flippa.service (make install DESTDIR=payload)
cp -a files/payload/. "${ROOTFS_DIR}/"

install -m 755 files/flippa-firstboot   "${ROOTFS_DIR}/usr/sbin/flippa-firstboot"
install -m 755 files/flippa-recovery    "${ROOTFS_DIR}/usr/sbin/flippa-recovery"
install -m 644 files/flippa-firstboot.service "${ROOTFS_DIR}/etc/systemd/system/"
install -D -m 644 files/dnsmasq-flippa.conf "${ROOTFS_DIR}/etc/NetworkManager/dnsmasq-shared.d/flippa.conf"
install -m 644 files/modules-load.conf  "${ROOTFS_DIR}/etc/modules-load.d/flippa.conf"
install -d "${ROOTFS_DIR}/etc/flippa"
cat > "${ROOTFS_DIR}/etc/flippa/image.env" <<EOF
FLIPPA_USER=${FIRST_USER_NAME}
FLIPPA_IMAGE_DATE=$(date -u +%Y-%m-%d)
EOF

# config.txt: interfaces + OTG gadget + commented LCD/buttons examples
cat files/config.txt.flippa >> "${ROOTFS_DIR}/boot/firmware/config.txt"

on_chroot <<- EOF
	systemctl enable flippa.service flippa-firstboot.service
	systemctl mask getty@tty1.service
	systemctl mask userconfig.service rpi-resize.service 2>/dev/null || true
	systemctl mask apt-daily.timer apt-daily-upgrade.timer man-db.timer 2>/dev/null || true
	systemctl set-default multi-user.target
EOF

# Let the first user run flippactl/flippa-recovery without a password prompt
cat > "${ROOTFS_DIR}/etc/sudoers.d/010_flippa" <<EOF
${FIRST_USER_NAME} ALL=(root) NOPASSWD: /usr/sbin/flippa-recovery, /usr/bin/systemctl restart flippa, /usr/bin/systemctl reload flippa
EOF
chmod 440 "${ROOTFS_DIR}/etc/sudoers.d/010_flippa"

# control socket group: first user may talk to the core
on_chroot <<- EOF
	groupadd -f -r flippa
	adduser ${FIRST_USER_NAME} flippa
EOF
mkdir -p "${ROOTFS_DIR}/etc/systemd/system/flippa.service.d"
cat > "${ROOTFS_DIR}/etc/systemd/system/flippa.service.d/10-socket-group.conf" <<EOF
[Service]
RuntimeDirectoryMode=0750
Group=flippa
UMask=0007
EOF

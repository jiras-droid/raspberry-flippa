#!/bin/bash -e
# Minimal base on top of pi-gen stage0+stage1 (we skip stage2 "Lite" on
# purpose: no build tools, no desktop, no extras).

if [ -n "${PUBKEY_SSH_FIRST_USER}" ]; then
	install -v -m 0700 -o 1000 -g 1000 -d "${ROOTFS_DIR}/home/${FIRST_USER_NAME}/.ssh"
	echo "${PUBKEY_SSH_FIRST_USER}" > "${ROOTFS_DIR}/home/${FIRST_USER_NAME}/.ssh/authorized_keys"
	chown 1000:1000 "${ROOTFS_DIR}/home/${FIRST_USER_NAME}/.ssh/authorized_keys"
	chmod 0600 "${ROOTFS_DIR}/home/${FIRST_USER_NAME}/.ssh/authorized_keys"
fi
if [ "${PUBKEY_ONLY_SSH}" = "1" ]; then
	sed -i -E 's/^#?[[:blank:]]*PasswordAuthentication.*/PasswordAuthentication no/' \
		"${ROOTFS_DIR}/etc/ssh/sshd_config"
fi

on_chroot <<- EOF
	systemctl enable ssh avahi-daemon NetworkManager
	for GRP in input spi i2c gpio; do groupadd -f -r "\$GRP"; done
	for GRP in adm dialout sudo video plugdev input gpio spi i2c netdev; do
		adduser ${FIRST_USER_NAME} \$GRP
	done
	usermod --pass='*' root
EOF
rm -f "${ROOTFS_DIR}/etc/ssh/"ssh_host_*_key*

if [ -n "${WPA_COUNTRY}" ]; then
	on_chroot <<- EOF
		SUDO_USER="${FIRST_USER_NAME}" raspi-config nonint do_wifi_country "${WPA_COUNTRY}" || true
	EOF
fi

on_chroot <<- EOF
	setupcon --force --save-only -v || true
EOF

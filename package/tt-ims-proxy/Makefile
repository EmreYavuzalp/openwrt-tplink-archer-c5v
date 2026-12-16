# SPDX-License-Identifier: LicenseRef-Proprietary
# Copyright (c) 2026 Emre Yavuzalp. Tum haklari saklidir. / All rights reserved.
#
# Turk Telekom ZTE IMS SIP proxy for Asterisk PJSIP (injects initial empty
# IMS Digest Authorization header and maps local Asterisk port to wan.46 IP).

include $(TOPDIR)/rules.mk

PKG_NAME:=tt-ims-proxy
PKG_VERSION:=1.0
PKG_RELEASE:=1
PKG_MAINTAINER:=Emre Yavuzalp
PKG_LICENSE:=LicenseRef-Proprietary
PKG_LICENSE_FILES:=LICENSE

include $(INCLUDE_DIR)/package.mk

define Package/tt-ims-proxy
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Telephony
  TITLE:=Turk Telekom IMS SIP proxy bridge for Asterisk
  DEPENDS:=+libc
endef

define Package/tt-ims-proxy/description
  Lightweight native UDP SIP proxy that bridges local Asterisk PJSIP
  (127.0.0.1:5062 <-> 127.0.0.1:5065) to Turk Telekom ZTE IMS SBC
  (0.0.0.0:5066 <-> <ims-proxy>:5060), injecting the required initial empty
  IMS Digest Authorization header and dynamically tracking the VLAN 46 IP.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -Os \
		-o $(PKG_BUILD_DIR)/tt-ims-proxy \
		$(PKG_BUILD_DIR)/tt-ims-proxy.c
endef

define Package/tt-ims-proxy/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/tt-ims-proxy $(1)/usr/sbin/tt-ims-proxy
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/tt-ims-proxy.init $(1)/etc/init.d/tt-ims-proxy
endef

$(eval $(call BuildPackage,tt-ims-proxy))

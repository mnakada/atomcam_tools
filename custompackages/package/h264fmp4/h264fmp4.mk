################################################################################
#
# h264fmp4
#
################################################################################

H264FMP4_VERSION = v0.1.0
H264FMP4_SITE = /src/custompackages/package/h264fmp4
H264FMP4_SITE_METHOD = local

define H264FMP4_BUILD_CMDS
	$(MAKE) -C $(@D)/src CC="$(TARGET_CC)" CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" all
endef

define H264FMP4_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/src/h264fmp4 $(TARGET_DIR)/usr/bin/h264fmp4
endef

$(eval $(generic-package))

################################################################################
#
# safir
#
################################################################################

# Our fork (github.com/GaliosUA/safir) at the v0.31 base SuperDrastic's OCR
# lookup was built against, plus our local feature work (kotonohate dict
# toggle, pitch accent) as one commit on top. Deliberately not rebased onto
# upstream's newer main.
SAFIR_VERSION = a92ea0dbc91e078bec3cbd8578a7e461c36301a3
SAFIR_SITE = https://github.com/GaliosUA/safir.git
SAFIR_SITE_METHOD = git
SAFIR_LICENSE = GPL-3.0
SAFIR_LICENSE_FILES = LICENSE
# host python3 packs the dictionary (tools/dict_packer.py, stdlib only)
SAFIR_DEPENDENCIES = host-python3

# Runtime assets (SuperDrastic, BananaFront and BananaDS read them from
# /usr/share/superdrastic/ocr): the VOCR model and text spotter from bee-san/vita-vn-ocr,
# JMdict (yomidevs/jmdict-yomitan) packed here as dict.bin, and the Kotonohate dictionaries
# (github.com/friedrich-de/kotonohate releases: terms-en.zip / terms-ja.zip, the Yomitan
# packs) packed here as kotonohate_en.bin / kotonohate_jp.bin. Hashes as in safir's
# tools/fetch_assets.py (JMdict) and the Kotonohate release page.
SAFIR_VOCR_URL = https://github.com/bee-san/vita-vn-ocr/releases/download/v0.5.0/VOCR6.2_N_w8g2.vocr
SAFIR_VOCR_SHA256 = 107cf084cc0c1a3a61ce4c3f9b9cf6b31d6dff80f0a1bdb94afd3f7ee9ae3bc9
SAFIR_SPOT_URL = https://github.com/bee-san/vita-vn-ocr/releases/download/v0.3.10-textspot8.1/textspot8_t64n8c16_w8.vtsp
SAFIR_SPOT_SHA256 = e129d41adfa02c658a7d13d6f98064e6ab6ce9a2bc8c7a56da700a21357b5e1c
SAFIR_JMDICT_URL = https://github.com/yomidevs/jmdict-yomitan/releases/download/2026-11-05/JMdict_english.zip
SAFIR_JMDICT_SHA256 = bb27b6b1e86ad86abf658dee09aeabe169674feb94213cbf112db23f6baa2ea7
# Kotonohate (friedrich-de/kotonohate): bump tag + hashes together when a newer release is taken
SAFIR_KOTONOHATE_TAG = 2026.12.27
SAFIR_KOTO_EN_URL = https://github.com/friedrich-de/kotonohate/releases/download/$(SAFIR_KOTONOHATE_TAG)/terms-en.zip
SAFIR_KOTO_EN_SHA256 = 9e2ac26172729ca4e697b103544e4644c83bd0059af34981a6e00a77d209bde4
SAFIR_KOTO_JA_URL = https://github.com/friedrich-de/kotonohate/releases/download/$(SAFIR_KOTONOHATE_TAG)/terms-ja.zip
SAFIR_KOTO_JA_SHA256 = 023d512ce9f51cb0932a091906eda1c50681a8764494010c52cfbe69a86887b6

define SAFIR_DOWNLOAD_ASSETS
	mkdir -p $(@D)/assets-dl
	wget -q -O $(@D)/assets-dl/VOCR6.2_N_w8g2.vocr $(SAFIR_VOCR_URL)
	printf '%s  %s\n' $(SAFIR_VOCR_SHA256) $(@D)/assets-dl/VOCR6.2_N_w8g2.vocr | sha256sum -c -
	wget -q -O $(@D)/assets-dl/textspot8_t64n8c16_w8.vtsp $(SAFIR_SPOT_URL)
	printf '%s  %s\n' $(SAFIR_SPOT_SHA256) $(@D)/assets-dl/textspot8_t64n8c16_w8.vtsp | sha256sum -c -
	wget -q -O $(@D)/assets-dl/JMdict_english.zip $(SAFIR_JMDICT_URL)
	printf '%s  %s\n' $(SAFIR_JMDICT_SHA256) $(@D)/assets-dl/JMdict_english.zip | sha256sum -c -
	wget -q -O $(@D)/assets-dl/terms-en.zip $(SAFIR_KOTO_EN_URL)
	printf '%s  %s\n' $(SAFIR_KOTO_EN_SHA256) $(@D)/assets-dl/terms-en.zip | sha256sum -c -
	wget -q -O $(@D)/assets-dl/terms-ja.zip $(SAFIR_KOTO_JA_URL)
	printf '%s  %s\n' $(SAFIR_KOTO_JA_SHA256) $(@D)/assets-dl/terms-ja.zip | sha256sum -c -
endef
SAFIR_POST_EXTRACT_HOOKS += SAFIR_DOWNLOAD_ASSETS

define SAFIR_BUILD_CMDS
	cd $(@D) && $(HOST_DIR)/bin/python3 tools/dict_packer.py assets-dl/JMdict_english.zip -o assets-dl/dict.bin
	cd $(@D) && $(HOST_DIR)/bin/python3 tools/dict_packer.py assets-dl/terms-en.zip -o assets-dl/kotonohate_en.bin
	cd $(@D) && $(HOST_DIR)/bin/python3 tools/dict_packer.py assets-dl/terms-ja.zip -o assets-dl/kotonohate_jp.bin
endef

define SAFIR_INSTALL_TARGET_CMDS
	mkdir -p $(TARGET_DIR)/usr/share/superdrastic/ocr
	$(INSTALL) -D -m 0644 $(@D)/assets-dl/VOCR6.2_N_w8g2.vocr $(TARGET_DIR)/usr/share/superdrastic/ocr/
	$(INSTALL) -D -m 0644 $(@D)/assets-dl/textspot8_t64n8c16_w8.vtsp $(TARGET_DIR)/usr/share/superdrastic/ocr/
	$(INSTALL) -D -m 0644 $(@D)/assets-dl/dict.bin $(TARGET_DIR)/usr/share/superdrastic/ocr/
	$(INSTALL) -D -m 0644 $(@D)/assets-dl/kotonohate_en.bin $(TARGET_DIR)/usr/share/superdrastic/ocr/
	$(INSTALL) -D -m 0644 $(@D)/assets-dl/kotonohate_jp.bin $(TARGET_DIR)/usr/share/superdrastic/ocr/
endef

$(eval $(generic-package))

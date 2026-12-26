################################################################################
#
# mesa3d-panvk26
#
################################################################################

MESA3D_PANVK26_VERSION = 26.3.1
MESA3D_PANVK26_SOURCE = mesa-$(MESA3D_PANVK26_VERSION).tar.xz
MESA3D_PANVK26_SITE = https://archive.mesa3d.org
MESA3D_PANVK26_LICENSE = MIT, SGI, Khronos
MESA3D_PANVK26_LICENSE_FILES = docs/license.rst licenses/MIT licenses/SGI-B-2.0
MESA3D_PANVK26_INSTALL_STAGING = YES
# The target build compiles Panfrost's shaders with the host build's panfrost_compile and mesa_clc
# (mesa-clc=system, precomp-compiler=system below), the same split as Buildroot's mesa3d.
MESA3D_PANVK26_DEPENDENCIES = \
	host-bison \
	host-flex \
	host-python-mako \
	host-python-packaging \
	host-python-pyyaml \
	host-mesa3d-panvk26 \
	libdrm \
	zlib

# PanVK alone, privately: only libvulkan_panfrost.so (and its ICD json) are installed to the target,
# under /usr/lib/dsperate/vulkan, where run-dsperate points VK_ICD_FILENAMES for DSperate alone. The
# system Mesa (mesa3d-panfrost 25.0) keeps serving everything else: its PanVK enumerates no device on
# the Mali-G52 (experimental there, and no HOST_CACHED memory type or shaderInt64, both of which
# DSperate's Vulkan device creation requires), while 26.3's PanVK has them. The gallium driver is
# built only because PanVK shares its compiler; nothing of it is installed.
MESA3D_PANVK26_CONF_OPTS = \
	-Dgallium-drivers=panfrost \
	-Dvulkan-drivers=panfrost \
	-Dplatforms= \
	-Dllvm=disabled \
	-Dglx=disabled \
	-Dglvnd=disabled \
	-Degl=enabled \
	-Dgbm=enabled \
	-Dopengl=true \
	-Dgles1=disabled \
	-Dgles2=enabled \
	-Dshared-glapi=enabled \
	-Dgallium-va=disabled \
	-Dgallium-rusticl=false \
	-Dmicrosoft-clc=disabled \
	-Dvideo-codecs= \
	-Dxmlconfig=disabled \
	-Dexpat=disabled \
	-Dzstd=disabled \
	-Dvalgrind=disabled \
	-Dlibunwind=disabled \
	-Dlmsensors=disabled \
	-Dbuild-tests=false \
	-Dtools= \
	-Dmesa-clc=system \
	-Dprecomp-compiler=system \
	-Dspirv-tools=disabled \
	-Ddisplay-info=disabled

define MESA3D_PANVK26_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/buildroot-build/src/panfrost/vulkan/libvulkan_panfrost.so \
		$(TARGET_DIR)/usr/lib/dsperate/vulkan/libvulkan_panfrost.so
	$(INSTALL) -D -m 0644 $(MESA3D_PANVK26_PKGDIR)/panfrost_icd.json \
		$(TARGET_DIR)/usr/lib/dsperate/vulkan/panfrost_icd.json
endef

# The host build (the clc tools the target build runs): the host variant of this same package,
# built with the host LLVM, as Buildroot's mesa3d does for its host-mesa3d.
HOST_MESA3D_PANVK26_CONF_ENV = \
	LLVM_CONFIG="$(HOST_DIR)/bin/llvm-config"

HOST_MESA3D_PANVK26_CONF_OPTS = \
	-Dcpp_rtti=false \
	-Dglvnd=disabled \
	-Dgallium-drivers= \
	-Dtools=panfrost \
	-Dinstall-mesa-clc=true \
	-Dllvm=enabled \
	-Dmesa-clc=enabled \
	-Dplatforms= \
	-Dprecomp-compiler=enabled \
	-Dinstall-precomp-compiler=true \
	-Dglx=disabled \
	-Dvulkan-drivers=

HOST_MESA3D_PANVK26_DEPENDENCIES = \
	host-libclc \
	host-libdrm \
	host-llvm \
	host-python-mako \
	host-python-pyyaml \
	host-spirv-tools \
	host-spirv-llvm-translator

define HOST_MESA3D_PANVK26_INSTALL_CMDS
	$(INSTALL) -D -m 0755 $(@D)/buildroot-build/src/compiler/clc/mesa_clc $(HOST_DIR)/bin/mesa_clc
	$(INSTALL) -D -m 0755 $(@D)/buildroot-build/src/compiler/spirv/vtn_bindgen2 $(HOST_DIR)/bin/vtn_bindgen2
	$(INSTALL) -D -m 0755 $(@D)/buildroot-build/src/panfrost/clc/panfrost_compile $(HOST_DIR)/bin/panfrost_compile
endef

$(eval $(meson-package))
$(eval $(host-meson-package))

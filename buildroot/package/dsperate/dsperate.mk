################################################################################
#
# dsperate: DSperate, the Nintendo DS emulator by beebono (a reimplementation
# aiming at DraStic-level performance, its JIT and software renderer checked
# against melonDS). Built with CMake: the SDL frontend (KMSDRM dual-window on
# the handhelds, its Vulkan lean rasterizer falls back to OpenGL ES and then
# to the software renderer where Vulkan is unavailable) and the headless
# harness. Its launcher is run-dsperate (docs/EMULATORS.md).
#
################################################################################

DSPERATE_VERSION = 6e87946d10732cd6d56b6399bdf4d53029086b42
DSPERATE_SITE = https://github.com/beebono/DSperate.git
DSPERATE_SITE_METHOD = git
DSPERATE_LICENSE = GPL-3.0-or-later
DSPERATE_LICENSE_FILES = LICENSE
# SDL2 (the frontend, KMSDRM for the two panels), Vulkan headers (the lean
# rasterizer compiles against them; the loader is dlopened at run time)
DSPERATE_DEPENDENCIES = sdl2 vulkan-headers host-pkgconf

# The handhelds' build: its A64 recompiler and NEON kernels, tuned for the
# Cortex-A55. No Wayland (the image has none; the dmabuf scanout tier is
# skipped with it). PGO profiles are committed upstream (pgo/) but not used
# yet: they are built for a specific compiler and need checking against the
# toolchain's GCC before DSPERATE_PGO=use is turned on here.
DSPERATE_CONF_OPTS = \
	-DDSPERATE_SDL=ON \
	-DDSPERATE_HEADLESS=ON \
	-DDSPERATE_TESTS=OFF \
	-DDSPERATE_WAYLAND=OFF \
	-DDSPERATE_TUNE=-mcpu=cortex-a55

# Upstream has no install() rules, so the binaries are copied by hand. Buildroot's cmake-package
# configures in-tree (the build files land in $(@D) itself, objects under src/...), so the executables
# are at src/frontend/... relative to $(@D) -- not in a build/ subdirectory, which only an
# out-of-source configure creates. (The first CI build linked both binaries fine and then failed here:
# cannot stat .../build/src/frontend/sdl/dsperate.)
define DSPERATE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/src/frontend/sdl/dsperate $(TARGET_DIR)/usr/bin/dsperate
	$(INSTALL) -D -m 0755 $(@D)/src/frontend/headless/dsperate-headless $(TARGET_DIR)/usr/bin/dsperate-headless
endef

$(eval $(cmake-package))

# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# make emu, included from the Makefile. It lives here rather than there so
# that changing it is an emulator-only change, which CI does not build or
# release (paths-ignore in .github/workflows).

## Build MD/MegaDrive for this computer and run it in Hatari with EmuMD (see
## README.md). TOS= a TOS image (default: EmuMD's EmuTOS); RECORD=FILE.avi
## records picture and sound until you quit; EMUMD= another EmuMD checkout.
EMUMD ?= emu/emumd
.PHONY: emu
emu:
	$(EMUMD)/tools/mdfw run $(if $(TOS),--tos $(TOS)) $(if $(RECORD),--record $(RECORD))

## The same on a TT. A TT needs EmuTOS's 512k image -- the 256k one EmuMD
## downloads cannot run one, and Hatari then quietly runs an STE instead --
## so it is downloaded into EmuMD's cache, beside that one, the first time.
## TOS= (a TOS 3.06 image, say) and RECORD= as for emu.
EMUTOS_TT_VERSION ?= 1.4
EMUMD_CACHE_DIR = $(or $(EMUMD_CACHE),$(or $(XDG_CACHE_HOME),$(HOME)/.cache)/emumd)
EMUTOS_TT_DIR = $(EMUMD_CACHE_DIR)/emutos-512k-$(EMUTOS_TT_VERSION)
EMUTOS_TT = $(EMUTOS_TT_DIR)/etos512uk.img
.PHONY: emu-tt
emu-tt: $(if $(TOS),,$(EMUTOS_TT))
	$(EMUMD)/tools/mdfw run --machine tt --tos $(or $(TOS),$(EMUTOS_TT)) \
	    $(if $(RECORD),--record $(RECORD))

# The image is unpacked under another name and renamed last, so an
# interrupted download is tried again next time.
$(EMUTOS_TT):
	@echo "Downloading EmuTOS $(EMUTOS_TT_VERSION) (512k)"
	@set -e; mkdir -p "$(EMUTOS_TT_DIR)"; \
	curl -fsSL -o "$(EMUTOS_TT_DIR)/emutos.zip" \
	    "https://downloads.sourceforge.net/project/emutos/emutos/$(EMUTOS_TT_VERSION)/emutos-512k-$(EMUTOS_TT_VERSION).zip"; \
	python3 -c 'import sys, zipfile; open(sys.argv[2], "wb").write(zipfile.ZipFile(sys.argv[1]).read(sys.argv[3]))' \
	    "$(EMUTOS_TT_DIR)/emutos.zip" "$(EMUTOS_TT).part" "emutos-512k-$(EMUTOS_TT_VERSION)/etos512uk.img"; \
	mv "$(EMUTOS_TT).part" "$(EMUTOS_TT)"; \
	rm -f "$(EMUTOS_TT_DIR)/emutos.zip"

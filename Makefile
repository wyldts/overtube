# Define paths.
PWD := $(shell pwd)
MISC_PATH := $(PWD)/misc
MK_PATH := $(MISC_PATH)/mk
SCRIPTS_PATH := $(MISC_PATH)/scripts
SPECS_PATH := $(MISC_PATH)/specs
NPDM_JSON_PATH := $(MISC_PATH)/npdm-json
TIZENTUBE_BUNDLE := $(PWD)/assets/tizentube.js
NXTUBE_BOOTSTRAP_BUNDLE := $(PWD)/assets/nxtube_ota_bootstrap.js
TIZENTUBE_BUILD_SCRIPT := $(SCRIPTS_PATH)/build-tizentube.sh
TIZENTUBE_ROLLUP_CONFIG := $(MISC_PATH)/tizentube/rollup.config.mjs
NXTUBE_BOOTSTRAP_ROLLUP_CONFIG := $(MISC_PATH)/tizentube/bootstrap.rollup.config.mjs
NXTUBE_BOOTSTRAP_SOURCE := $(MISC_PATH)/tizentube/nxtube_ota_bootstrap.js
NXTUBE_BOOTSTRAP_TEST := $(MISC_PATH)/tizentube/bootstrap-smoke-test.mjs
TIZENTUBE_SOURCES := $(shell find $(PWD)/third_party/TizenTube/mods \
	-path '*/node_modules' -prune -o -type f -print 2>/dev/null)
GENERATED_BINFILES := tizentube.js nxtube_ota_bootstrap.js
DIAGNOSTIC_OVERLAY ?= 0

ifneq ($(DIAGNOSTIC_OVERLAY),0)
ifneq ($(DIAGNOSTIC_OVERLAY),1)
    $(error DIAGNOSTIC_OVERLAY must be 0 or 1)
endif
endif

# To configure exlaunch, edit config.mk.
include $(PWD)/config.mk

# Define common variables.
NAME := $(shell basename $(PWD))
OUT := $(PWD)/deploy
SD_OUT := atmosphere/contents/$(PROGRAM_ID)/exefs


# Set load kind specific variables.
ifeq ($(LOAD_KIND), Module)
    LOAD_KIND_ENUM := 2
    # TODO: support subsdkX?
    BINARY_NAME := subsdk9
    SPECS_NAME := module.specs
    MK_NAME := module.mk
else ifeq ($(LOAD_KIND), AsRtld)
    LOAD_KIND_ENUM := 1
    BINARY_NAME := rtld
    SPECS_NAME := as_rtld.specs
    MK_NAME := as_rtld.mk
else
    $(error LOAD_KIND is invalid, please check config.mk)
endif

.PHONY: clean all tizentube debug-overlay

# Built internal C flags variable.
EXL_CFLAGS   := $(C_FLAGS) -DEXL_LOAD_KIND=$(LOAD_KIND) -DEXL_LOAD_KIND_ENUM=$(LOAD_KIND_ENUM) -DEXL_PROGRAM_ID=0x$(PROGRAM_ID)
EXL_CXXFLAGS := $(CXX_FLAGS) \
	-DNXTUBE_DIAGNOSTIC_OVERLAY=$(DIAGNOSTIC_OVERLAY)

# Export all of our variables to sub-makes and sub-processes.
export

include $(MK_PATH)/$(MK_NAME)
include $(MK_PATH)/common.mk
include $(MK_PATH)/deploy.mk
include $(MK_PATH)/npdm.mk

$(TIZENTUBE_BUNDLE): $(TIZENTUBE_BUILD_SCRIPT) $(TIZENTUBE_ROLLUP_CONFIG) \
		$(NXTUBE_BOOTSTRAP_ROLLUP_CONFIG) $(NXTUBE_BOOTSTRAP_SOURCE) \
		$(NXTUBE_BOOTSTRAP_TEST) $(TIZENTUBE_SOURCES)
	@$(SHELL) $(TIZENTUBE_BUILD_SCRIPT)

$(NXTUBE_BOOTSTRAP_BUNDLE): $(TIZENTUBE_BUNDLE)
	@[ -f "$@" ] || $(SHELL) $(TIZENTUBE_BUILD_SCRIPT)

$(BUILD): $(TIZENTUBE_BUNDLE) $(NXTUBE_BOOTSTRAP_BUNDLE)

tizentube:
	@$(SHELL) $(TIZENTUBE_BUILD_SCRIPT)

debug-overlay:
	@$(MAKE) clean
	@$(MAKE) DIAGNOSTIC_OVERLAY=1 all

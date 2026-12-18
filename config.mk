#----------------------------- User configuration -----------------------------

# Common settings
#------------------------

# How you're loading your module. Used to determine how to find the target module. (AsRtld/Module/Kip)
LOAD_KIND := Module

# Program you're targetting. Used to determine where to deploy your files.
PROGRAM_ID := 01003A400C3DA000

# Package the same module for the official app and the commonly retitled
# patched 2.0.0 release. The module selects YouTube hooks at build time, so
# both title IDs use identical binaries.
PACKAGE_PROGRAM_IDS := 01003A400C3DA000 05003A400C3DA000

# Optional path to copy the final ELF to, for convenience.
ELF_EXTRACT :=

# Python command to use. Must be Python 3.4+.
PYTHON := python3

# NPDM capabilities for the YouTube replacement. This must be CONFIG_JSON:
# devkitPro's switch_rules ignores the older NPDM_JSON variable.
CONFIG_JSON := misc/npdm-json/application.json

# Optional custom main.npdm. It must grant svcMapProcessMemory (0x74) and
# svcUnmapProcessMemory (0x75); an unmodified stock YouTube NPDM will crash
# during exlaunch initialization.
BASE_NPDM :=

# Additional C/C++ flags to use.
C_FLAGS := 
CXX_FLAGS := 

# AsRtld settings
#------------------------

# Path to the SD card. Used to mount and deploy files on SD, likely with hekate UMS.
MOUNT_PATH := /mnt/k

# Module settings
#------------------------

# Settings for deploying over FTP. Used by the deploy-ftp.py script.
FTP_IP :=
FTP_PORT := 5000
FTP_USERNAME := anonymous
FTP_PASSWORD :=

# Settings for deploying to Ryu. Used by the deploy-ryu.sh script.
RYU_PATH :=

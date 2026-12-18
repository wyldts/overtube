#!/bin/bash
set -e

# Mount drive.
sudo mount ${MOUNT_PATH}
# Copy the module and NPDM to the configured title ID.
cp "${OUT}/${BINARY_NAME}" "${OUT}/main.npdm" "${MOUNT_PATH}${SD_OUT}"
# Unmount drive.
sudo umount ${MOUNT_PATH}

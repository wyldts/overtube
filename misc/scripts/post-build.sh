#!/bin/bash
set -e

OUT_NSO="${OUT}/${BINARY_NAME}"
OUT_NPDM="${OUT}/main.npdm"

# Clear older build.
rm -rf "${OUT}"

# Create out directory.
mkdir "${OUT}"

# Copy build into out
mv "${NAME}.nso" "${OUT_NSO}"

if [ -n "${BASE_NPDM:-}" ]; then
    if [ ! -f "${BASE_NPDM}" ]; then
        echo "BASE_NPDM does not exist: ${BASE_NPDM}" >&2
        exit 1
    fi
    cp "${BASE_NPDM}" "${OUT_NPDM}"
else
    mv "${NAME}.npdm" "${OUT_NPDM}"
fi

# Produce an installable Atmosphere tree for every compatible title ID. The
# retitled 2.0.0 package has been confirmed to accept the same NPDM.
for package_program_id in ${PACKAGE_PROGRAM_IDS:-${PROGRAM_ID}}; do
    PACKAGE_EXEFS="${OUT}/atmosphere/contents/${package_program_id}/exefs"
    mkdir -p "${PACKAGE_EXEFS}"
    cp "${OUT_NSO}" "${PACKAGE_EXEFS}/${BINARY_NAME}"
    cp "${OUT_NPDM}" "${PACKAGE_EXEFS}/main.npdm"
done

# Copy ELF to user path if defined.
if [ -n "${ELF_EXTRACT:-}" ]; then
    cp "$NAME.elf" "$ELF_EXTRACT"
fi

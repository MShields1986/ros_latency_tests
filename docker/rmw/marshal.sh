#!/usr/bin/env bash
# Marshal transport (src/latency_tests_marshal). The chain hop uses zenoh-c directly, from
# zenoh_cpp_vendor. LatencyRecords go through rmw_zenoh_cpp, the same as in the zenoh service. Thus
# this script installs rmw_zenoh_cpp (which includes zenoh_cpp_vendor) and its router entrypoint.
#
# The script also puts the patched Marshal library in /opt/marshal_src. This repository does not contain
# the library. The script downloads the zip file of the author and applies the patches. The patch script
# makes sure that the zip file and the result are correct.
set -euo pipefail

MARSHAL_ZIP_URL=https://unravel.org/unravel.zip
MARSHAL_PATCHES_URL=https://github.com/MShields1986/marshal_patches.git
MARSHAL_PATCHES_VERSION=4d3eb89c335a465f38858e64ca7cc6684e119b76c8bca793d40201f65f16c633

"$(dirname "$0")/zenoh.sh"

apt-get update
apt-get install -y --no-install-recommends ca-certificates curl git unzip

TMP=$(mktemp -d)
git clone -q "${MARSHAL_PATCHES_URL}" "${TMP}/marshal_patches"
git -C "${TMP}/marshal_patches" checkout -q "${MARSHAL_PATCHES_VERSION}"
curl -fsSL --retry 3 -o "${TMP}/unravel.zip" "${MARSHAL_ZIP_URL}"
"${TMP}/marshal_patches/apply_patches.sh" "${TMP}/unravel.zip" /opt/marshal_src
rm -rf "${TMP}" /opt/marshal_src/.git

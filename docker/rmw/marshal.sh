#!/usr/bin/env bash
# Marshal transport (src/latency_tests_marshal). The chain hop uses zenoh-c from zenoh_cpp_vendor
# directly; LatencyRecords go through rmw_zenoh_cpp exactly as in the zenoh service, so install
# that (it brings zenoh_cpp_vendor) together with its router entrypoint.
set -euo pipefail
"$(dirname "$0")/zenoh.sh"

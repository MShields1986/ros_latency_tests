#!/usr/bin/env bash
# Marshal transport (src/latency_tests_marshal). The chain hop uses zenoh-c directly, from
# zenoh_cpp_vendor. LatencyRecords go through rmw_zenoh_cpp, the same as in the zenoh service. Thus
# this script installs rmw_zenoh_cpp (which includes zenoh_cpp_vendor) and its router entrypoint.
set -euo pipefail
"$(dirname "$0")/zenoh.sh"

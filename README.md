# ros_latency_tests

Latency tests for different ROS 2 middlewares and message types.

A publisher emits stamped messages at a fixed rate into a chain of zero or
more forwarders, terminating at a subscriber. Every node publishes a
`latency_tests_msgs/LatencyRecord` on `/latency/records` as it processes each
message; a collector correlates them and writes per-hop + end-to-end CSVs
(plus a summary) to `data/results/`.

```mermaid
flowchart LR
    P([publisher<br/>node_index=0]):::pub
    F1([forwarder_1<br/>node_index=1]):::fwd
    F2([forwarder_2<br/>node_index=2]):::fwd
    S([subscriber<br/>node_index=N-1]):::sub
    C[[latency_collector<br/>CSV writer]]:::col

    P -- "/chain/hop_0" --> F1
    F1 -- "/chain/hop_1" --> F2
    F2 -- "... /chain/hop_{N-2}" --> S

    P -. "LatencyRecord" .-> C
    F1 -. "LatencyRecord" .-> C
    F2 -. "LatencyRecord" .-> C
    S -. "LatencyRecord" .-> C

    classDef pub fill:#cfe8ff,stroke:#1f6feb,color:#0a2540;
    classDef fwd fill:#fff3b0,stroke:#a07f00,color:#402c00;
    classDef sub fill:#d4f5d4,stroke:#1a7f1a,color:#0b3f0b;
    classDef col fill:#eeeeee,stroke:#555,color:#222;
```

`num_nodes=2` is pub → sub with no forwarders (single hop).
`num_nodes=5` is pub → fwd → fwd → fwd → sub (four hops).
All nodes run inside one multi-threaded composable container.

The plots below shows a single hop pub → sub latency for:

- std_msgs/Float64

- geometry_msgs/TransformStamped

- sensor_msgs/PointCloud2 at 1 MB

DDS choices of cyclonedds, fastdds, fastdds_dynamic, and zenoh are compared against rclcpp zero-copy intra-process communication (the `ipc` service).
The 6.8.0-149 runs also include the Marshal message format through Zenoh (`marshal_zenoh_inplace` and `marshal_zenoh_copy`).
The `marshal_zenoh_inplace` receivers read only the message header, thus this result is a minimum latency. Refer to [Marshal](#marshal).
Transmission rates were 20 Hz and data was collected for 600 seconds in all cases.
Each plot is for a different Linux kernel.

**6.8.0-149-generic** (includes zero-copy IPC and Marshal comparison)

<img src="img/violin_all_6.8.0-149-generic.png" width=80% height=80%>

**7.0.0-29-generic** (includes zero-copy IPC comparison)

<img src="https://github.com/MShields1986/ros_latency_tests/blob/main/img/violin_all_7.0.0-29-generic.png" width=80% height=80%>

**5.15.0-139-generic**

<img src="https://github.com/MShields1986/ros_latency_tests/blob/main/img/violin_all_5.15.0-139-generic.png" width=80% height=80%>

**5.15.119-rt65**

<img src="https://github.com/MShields1986/ros_latency_tests/blob/main/img/violin_all_5.15.119-rt65.png" width=80% height=80%>

**6.8.0-107-generic**

<img src="https://github.com/MShields1986/ros_latency_tests/blob/main/img/violin_all_6.8.0-107-generic.png" width=80% height=80%>

## Quick start

```shell
git clone https://github.com/MShields1986/ros_latency_tests.git
cd ros_latency_tests

# Run one RMW end-to-end (no plot):
./run_single.sh cyclonedds

# Run every Tier 1 RMW and then plot the distributions:
./run_all.sh
# override the list:
./run_all.sh "cyclonedds zenoh"
```

Results land in `data/results/` as
`latency_<rmw>_<msg>_<N>nodes_<T>threads_<actual_payload>B_<rate>hz_<ipc|noipc>_<ts>.csv`,
each with a `#`-prefixed metadata header (pipeline config, intra-process flag,
host, CPU, OS, kernel). `run_all.sh` additionally emits a `violin_*.png` —
its title and subtitle are pulled from the CSV metadata, so the CPU model,
OS and kernel shown on the plot reflect the machine that *produced* the data,
not the one running the plotter.

## Knobs

Pass launch args after the service name via `docker compose run`, e.g.

```shell
docker compose -f docker/docker-compose.yaml run --rm cyclonedds \
  ros2 launch latency_tests latency_pipeline.launch.py \
    message_type:=sensor_msgs/PointCloud2 \
    payload_bytes:=1048576 \
    num_nodes:=5 \
    num_threads:=1 \
    publish_rate_hz:=100.0 \
    use_intra_process_comms:=true \
    duration_s:=30.0
```

| launch arg                | default                        | notes |
|---------------------------|--------------------------------|-------|
| `message_type`            | `geometry_msgs/PoseStamped`    | see the list below |
| `num_nodes`               | `2`                            | pub + forwarders + sub, `>=2` |
| `num_threads`             | `2`                            | executor threads in container (0 = hw concurrency) |
| `payload_bytes`           | `1024`                         | target serialized size for variable-length fields |
| `publish_rate_hz`         | `10.0`                         | publisher tick rate |
| `use_intra_process_comms` | `false`                        | enable rclcpp zero-copy IPC on every chain node (publisher uses `unique_ptr`+`move`); recorded in CSV and the plot label |
| `warmup_s`                | `10.0`                         | delay before the publisher starts |
| `duration_s`              | `600.0`                        | seconds before the launch shuts itself down |
| `transport`               | `$LATENCY_TRANSPORT` or `rmw`  | `marshal` sends each chain hop as a Marshal message through Zenoh. The `marshal*` services set this value. |
| `marshal_read`            | `$MARSHAL_READ` or `inplace`   | For Marshal receivers only. `inplace` uses the message in place. `copy` decodes it into the rosidl C struct. |

Supported `message_type` values come from `src/latency_tests/launch/latency_pipeline.launch.py` (`_TYPE_TAGS`).
Adding a new one is one `.cpp` line in `src/latency_tests/src/components/` plus the tag in that map.

## Test matrix (`run_all.sh`)

`run_all.sh` runs the cartesian product of every axis.
Each axis is a space-separated list and can be overridden from the environment:

```shell
MATRIX_RMWS="cyclonedds zenoh ipc" \
MATRIX_MESSAGES="sensor_msgs/PointCloud2 sensor_msgs/Image" \
MATRIX_PAYLOADS="1024 1048576" \
MATRIX_NODES="2 5" \
MATRIX_THREADS="1 4" \
MATRIX_IPCS="false" \
MATRIX_RATE=50.0 \
MATRIX_DURATION=30.0 \
./run_all.sh
```

The `ipc` service always runs with `use_intra_process_comms:=true` regardless of `MATRIX_IPCS`.
DDS services use `MATRIX_IPCS` (default `"false"`); set it to `"false true"` to also benchmark
each DDS variant with IPC routing enabled (useful for isolating middleware overhead from
transport overhead).

Legacy form `./run_all.sh "cyclonedds zenoh"` still works — the positional argument replaces `MATRIX_RMWS`.
When every axis is a single value, the matrix collapses to a single run.

## Supported middlewares

| service | RMW | status |
|---|---|---|
| `cyclonedds` | `rmw_cyclonedds_cpp` | ✅ |
| `fastdds` | `rmw_fastrtps_cpp` | ✅ |
| `fastdds_dynamic` | `rmw_fastrtps_dynamic_cpp` | ✅ |
| `zenoh` | `rmw_zenoh_cpp` | ✅ (router started in container) |
| `ipc` | rclcpp zero-copy intra-process (CycloneDDS installed but not exercised) | ✅ |
| `marshal` | Marshal message format through Zenoh, used in place (`rmw_zenoh_cpp` sends the records) | ✅ refer to [Marshal](#marshal) |
| `marshal_copy` | Same as `marshal`, but the receivers decode the message into the rosidl C struct | ✅ refer to [Marshal](#marshal) |
| `iceoryx` | `rmw_iceoryx_cpp` (v1) | ⚠ exploratory |
| `iceoryx2` | — | 🚧 placeholder, not implemented |
| `agnocast` | — | 🚧 placeholder, not implemented |

## Supported messages

| package | type | payload field? |
|---|---|---|
| `sensor_msgs` | `PointCloud2` | ✅ |
| `sensor_msgs` | `Image` | ✅ |
| `sensor_msgs` | `Imu` | — |
| `sensor_msgs` | `LaserScan` | ✅ |
| `sensor_msgs` | `JointState` | ✅ |
| `sensor_msgs` | `PointCloud` | ✅ |
| `sensor_msgs` | `Range` | — |
| `sensor_msgs` | `Temperature` | — |
| `sensor_msgs` | `FluidPressure` | — |
| `nav_msgs` | `Odometry` | — |
| `nav_msgs` | `Path` | ✅ |
| `geometry_msgs` | `PointStamped` | — |
| `geometry_msgs` | `PoseStamped` | — |
| `geometry_msgs` | `TwistStamped` | — |
| `geometry_msgs` | `WrenchStamped` | — |
| `geometry_msgs` | `TransformStamped` | — |
| `std_msgs` | `Header` | — |
| `std_msgs` | `String` | ✅ |
| `std_msgs` | `Bool` | — |
| `std_msgs` | `Byte` | — |
| `std_msgs` | `Char` | — |
| `std_msgs` | `ColorRGBA` | — |
| `std_msgs` | `Empty` | — |
| `std_msgs` | `Float32` | — |
| `std_msgs` | `Float64` | — |
| `std_msgs` | `Int8`, `Int16`, `Int32`, `Int64` | — |
| `std_msgs` | `UInt8`, `UInt16`, `UInt32`, `UInt64` | — |
| `std_msgs` | `MultiArrayDimension` | — |
| `std_msgs` | `MultiArrayLayout` | — |
| `std_msgs` | `ByteMultiArray` | ✅ |
| `std_msgs` | `Float32MultiArray`, `Float64MultiArray` | ✅ |
| `std_msgs` | `Int8MultiArray`, `Int16MultiArray`, `Int32MultiArray`, `Int64MultiArray` | ✅ |
| `std_msgs` | `UInt8MultiArray`, `UInt16MultiArray`, `UInt32MultiArray`, `UInt64MultiArray` | ✅ |

Types marked with ✅ have a variable-length field that is sized to`payload_bytes`; unmarked types are fixed-size and ignore that knob.

Note: `std_msgs` primitives have no `std_msgs/Header`, so they can't carry the `pipeline_id:<seq>` correlation id through a chain. Forwarders fall back to a local counter, which is fine for `num_nodes=2` (pub → sub) but can give misleading hop numbers in longer chains if any drops occur. For multi-hop runs prefer a type with a header.

## Marshal

The `marshal` and `marshal_copy` services change the message format, and not the middleware. They compare CDR
with [Marshal](https://unravel.org), a binary format by Eskil Steenberg. A Marshal message contains its own
schema. The transport code is in `src/latency_tests_marshal`.

This repository does not contain the Marshal library. The Docker build downloads
[unravel.zip](https://unravel.org/unravel.zip) from the author and applies the patches from
[marshal_patches](https://github.com/MShields1986/marshal_patches). The build stops if the zip file is not the release
that the patches are for. If you build `latency_tests_marshal` without Docker, use the procedure in `marshal_patches`
to put the library in your workspace.

```shell
./run_single.sh marshal
MATRIX_RMWS="zenoh marshal marshal_copy" ./run_all.sh
```

**CAUTION:** Be careful when you compare `marshal` with the other services. The `marshal` receivers verify the
message, but they read only its header. They do not read the payload. The RMW services always deserialize the full
message. Thus the `marshal` result is the minimum latency. A subscriber that reads all the data has a higher latency.

These are the differences between the services:

| | `zenoh` | `marshal` / `marshal_copy` |
|---|---|---|
| chain hop | `rmw_zenoh_cpp` serializes to CDR, sends the bytes through Zenoh, and deserializes them into the C++ message. | The publisher builds the Marshal message directly in a buffer. A Zenoh session sends it (same zenoh-c 1.10 as `rmw_zenoh_cpp`). The receiver verifies the message. Then it uses the message in place (`marshal`), or decodes it into the rosidl C struct (`marshal_copy`). |
| message content | `payload_traits<T>::fill` | The same C++ message, converted one time to the rosidl C struct. |
| schema | rosidl typesupport | Generated at the start from `rosidl_typesupport_introspection_c`. |
| correlation | `header.stamp` and `header.frame_id = pipeline:seq`, set for each message | The same fields, set for each message. The receiver reads them from the Marshal message. |
| callback thread | Executor thread. Zenoh gives the sample to the executor. | Executor thread. Zenoh gives the sample to the executor through an `rclcpp::Waitable`. |
| forwarders | Deserialize, copy, and serialize again. | Send the received bytes with no changes. |
| `LatencyRecord`s | `rmw_zenoh_cpp` | `rmw_zenoh_cpp` (same router entrypoint) |

Notes:

- **Payload size:** `payload_bytes` in the CSV file is the CDR size of the message. Thus the plots put the Marshal
  runs and the RMW runs in the same group. The publisher writes the Marshal size to the log at the start. These are
  the sizes for the messages in the plot:

  | message | CDR | Marshal |
  |---|---:|---:|
  | Float64 | 12 B | 54 B |
  | TransformStamped | 84 B | 692 B |
  | PointCloud2 (1 MB) | 1,048,681 B | 1,049,409 B |

- **Shared memory:** all nodes are in one container process and use one Zenoh session. Thus Zenoh delivers the
  samples locally, by reference. This is also true for the `zenoh` service. Its shared memory function is off by
  default. Shared memory is important only if the nodes are in different processes.
- **Lost records:** the Marshal services lose some `LatencyRecord`s. The summary shows them as `dropped`. The table
  gives the number of lost records in the 6.8.0-149 runs, from approximately 12,000 messages in each run:

  | service | Float64 | TransformStamped | PointCloud2 |
  |---|---:|---:|---:|
  | `marshal` | 183 | 1 | 0 |
  | `marshal_copy` | 18 | 6 | 0 |
  | all other services | 0 | 0 | 0 |

  We do not know the cause. In 30-second test runs, counters showed that the Marshal chain delivered all messages,
  and that only the records were lost. We did not use these counters in the 600-second runs. An increase of the
  Zenoh `wait_before_drop` value did not correct the problem. KeepAll QoS for the records also did not correct it.
  If a record is lost, the results do not include that sample.
- **Limits:** this transport is not a full RMW. It has only KeepLast(100) QoS. It does not have graph or discovery
  functions.

ARG ROS_DISTRO=kilted

FROM ros:${ROS_DISTRO}-ros-base

SHELL ["/bin/bash", "-c"]
ENV DEBIAN_FRONTEND=noninteractive

# RMW selector: one of cyclonedds, fastdds, zenoh, marshal, iceoryx2, agnocast
ARG RMW_IMPL=cyclonedds
ENV RMW_IMPL=${RMW_IMPL}

# Install the selected RMW and export RMW_IMPLEMENTATION via /etc/profile.d
COPY docker/rmw /tmp/rmw
RUN chmod +x /tmp/rmw/*.sh \
 && /tmp/rmw/${RMW_IMPL}.sh \
 && rm -rf /var/lib/apt/lists/*

# Increase kernel network buffers (helps loopback DDS transports)
RUN echo 'net.core.rmem_max=2147483647'     >> /etc/sysctl.conf \
 && echo 'net.core.rmem_default=8388608'    >> /etc/sysctl.conf

# Build the workspace
COPY src /ros2_ws/src
WORKDIR /ros2_ws
# Only the marshal image contains the Marshal library and transport. marshal.sh supplies the library.
RUN if [ "${RMW_IMPL}" = "marshal" ]; then \
        mv /opt/marshal_src src/marshal && echo "-DMARSHAL_BUILD_TESTS=OFF" > /tmp/extra_cmake_args; \
    else \
        rm -rf src/latency_tests_marshal && : > /tmp/extra_cmake_args; \
    fi
RUN source /opt/ros/${ROS_DISTRO}/setup.bash \
 && rosdep update \
 && rosdep install -i --from-path src --rosdistro ${ROS_DISTRO} -y \
 && JOBS=$(( $(nproc) / 2 > 0 ? $(nproc) / 2 : 1 )) \
 && MAKEFLAGS="-j${JOBS}" colcon build --symlink-install \
        --parallel-workers "${JOBS}" \
        --cmake-args -DCMAKE_BUILD_TYPE=Release $(cat /tmp/extra_cmake_args) \
 && echo 'source /opt/ros/${ROS_DISTRO}/setup.bash' >> /root/.bashrc \
 && echo 'source /ros2_ws/install/setup.bash'       >> /root/.bashrc \
 && echo 'source /ros2_ws/install/setup.bash'       >> /ros_entrypoint.sh

# Ensure RMW_IMPLEMENTATION is exported in interactive shells and entrypoint.
RUN cat /etc/profile.d/latency_rmw.sh >> /root/.bashrc \
 && sed -i '/exec "$@"/d' /ros_entrypoint.sh \
 && echo 'source /etc/profile.d/latency_rmw.sh' >> /ros_entrypoint.sh \
 && echo 'exec "$@"' >> /ros_entrypoint.sh

ENTRYPOINT [ "/ros_entrypoint.sh" ]

ENV DEBIAN_FRONTEND=dialog

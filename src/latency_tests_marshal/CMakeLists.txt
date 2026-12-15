cmake_minimum_required(VERSION 3.8)
project(latency_tests_marshal C CXX)

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(ament_cmake REQUIRED)
set(DEPS
  rclcpp
  rclcpp_components
  rmw
  rosidl_runtime_c
  rosidl_runtime_cpp
  rosidl_typesupport_introspection_c
  latency_tests
  latency_tests_msgs
  std_msgs
  geometry_msgs
  nav_msgs
  sensor_msgs
)
foreach(PACKAGE ${DEPS})
  find_package(${PACKAGE} REQUIRED)
endforeach()
find_package(marshal REQUIRED)
find_package(zenoh_cpp_vendor REQUIRED)
find_package(zenohc REQUIRED)

# Schema generator and checksum functions (C). rosmarshal.c and rosmarshal.h are identical copies of the
# files in marshal_ros_compare/src, in the marshal_ros repository. Change them there, then copy them here.
add_library(rosmarshal STATIC src/rosmarshal.c)
set_target_properties(rosmarshal PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(rosmarshal PUBLIC include PRIVATE include/latency_tests_marshal)
target_link_libraries(rosmarshal marshal::marshal)
ament_target_dependencies(rosmarshal rosidl_runtime_c rosidl_typesupport_introspection_c)

add_library(latency_marshal_components SHARED
  src/components/geometry_msgs_point_stamped.cpp
  src/components/geometry_msgs_pose_stamped.cpp
  src/components/geometry_msgs_transform_stamped.cpp
  src/components/geometry_msgs_twist_stamped.cpp
  src/components/geometry_msgs_wrench_stamped.cpp
  src/components/nav_msgs_odometry.cpp
  src/components/nav_msgs_path.cpp
  src/components/sensor_msgs_fluid_pressure.cpp
  src/components/sensor_msgs_image.cpp
  src/components/sensor_msgs_imu.cpp
  src/components/sensor_msgs_joint_state.cpp
  src/components/sensor_msgs_laser_scan.cpp
  src/components/sensor_msgs_point_cloud2.cpp
  src/components/sensor_msgs_point_cloud.cpp
  src/components/sensor_msgs_range.cpp
  src/components/sensor_msgs_temperature.cpp
  src/components/std_msgs_bool.cpp
  src/components/std_msgs_byte.cpp
  src/components/std_msgs_byte_multi_array.cpp
  src/components/std_msgs_char.cpp
  src/components/std_msgs_color_rgba.cpp
  src/components/std_msgs_empty.cpp
  src/components/std_msgs_float32.cpp
  src/components/std_msgs_float32_multi_array.cpp
  src/components/std_msgs_float64.cpp
  src/components/std_msgs_float64_multi_array.cpp
  src/components/std_msgs_header.cpp
  src/components/std_msgs_int16.cpp
  src/components/std_msgs_int16_multi_array.cpp
  src/components/std_msgs_int32.cpp
  src/components/std_msgs_int32_multi_array.cpp
  src/components/std_msgs_int64.cpp
  src/components/std_msgs_int64_multi_array.cpp
  src/components/std_msgs_int8.cpp
  src/components/std_msgs_int8_multi_array.cpp
  src/components/std_msgs_multi_array_dimension.cpp
  src/components/std_msgs_multi_array_layout.cpp
  src/components/std_msgs_string.cpp
  src/components/std_msgs_u_int16.cpp
  src/components/std_msgs_u_int16_multi_array.cpp
  src/components/std_msgs_u_int32.cpp
  src/components/std_msgs_u_int32_multi_array.cpp
  src/components/std_msgs_u_int64.cpp
  src/components/std_msgs_u_int64_multi_array.cpp
  src/components/std_msgs_u_int8.cpp
  src/components/std_msgs_u_int8_multi_array.cpp
)
target_include_directories(latency_marshal_components PUBLIC include)
target_link_libraries(latency_marshal_components rosmarshal zenohc::lib ${CMAKE_DL_LIBS})
ament_target_dependencies(latency_marshal_components ${DEPS})
set_target_properties(latency_marshal_components PROPERTIES UNITY_BUILD ON)

foreach(TAG sensor_msgs_PointCloud2 sensor_msgs_Image sensor_msgs_Imu sensor_msgs_LaserScan sensor_msgs_JointState sensor_msgs_PointCloud sensor_msgs_Range sensor_msgs_Temperature sensor_msgs_FluidPressure nav_msgs_Odometry nav_msgs_Path geometry_msgs_PointStamped geometry_msgs_PoseStamped geometry_msgs_TwistStamped geometry_msgs_WrenchStamped geometry_msgs_TransformStamped std_msgs_Header std_msgs_String std_msgs_Bool std_msgs_Byte std_msgs_Char std_msgs_ColorRGBA std_msgs_Empty std_msgs_Float32 std_msgs_Float64 std_msgs_Int8 std_msgs_Int16 std_msgs_Int32 std_msgs_Int64 std_msgs_UInt8 std_msgs_UInt16 std_msgs_UInt32 std_msgs_UInt64 std_msgs_MultiArrayDimension std_msgs_MultiArrayLayout std_msgs_ByteMultiArray std_msgs_Float32MultiArray std_msgs_Float64MultiArray std_msgs_Int8MultiArray std_msgs_Int16MultiArray std_msgs_Int32MultiArray std_msgs_Int64MultiArray std_msgs_UInt8MultiArray std_msgs_UInt16MultiArray std_msgs_UInt32MultiArray std_msgs_UInt64MultiArray )
  rclcpp_components_register_nodes(latency_marshal_components
    "latency_tests_marshal::MarshalPublisher_${TAG}"
    "latency_tests_marshal::MarshalForwarder_${TAG}"
    "latency_tests_marshal::MarshalSubscriber_${TAG}"
  )
endforeach()

install(TARGETS latency_marshal_components
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin
)

ament_package()

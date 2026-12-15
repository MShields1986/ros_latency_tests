#pragma once

#include "rclcpp_components/register_node_macro.hpp"

#include "latency_tests_marshal/marshal_nodes.hpp"

// Marshal equivalent of LATENCY_REGISTER_COMPONENTS. This macro makes these component plugins:
//   latency_tests_marshal::MarshalPublisher_<TAG>
//   latency_tests_marshal::MarshalForwarder_<TAG>
//   latency_tests_marshal::MarshalSubscriber_<TAG>
#define LATENCY_REGISTER_MARSHAL_COMPONENTS(MSG_TYPE, TAG)                               \
    namespace latency_tests_marshal {                                                    \
    class MarshalPublisher_##TAG : public MarshalPublisher<MSG_TYPE> {                   \
    public:                                                                              \
        explicit MarshalPublisher_##TAG(const rclcpp::NodeOptions & options)             \
        : MarshalPublisher<MSG_TYPE>(options) {}                                         \
    };                                                                                   \
    class MarshalForwarder_##TAG : public MarshalForwarder<MSG_TYPE> {                   \
    public:                                                                              \
        explicit MarshalForwarder_##TAG(const rclcpp::NodeOptions & options)             \
        : MarshalForwarder<MSG_TYPE>(options) {}                                         \
    };                                                                                   \
    class MarshalSubscriber_##TAG : public MarshalSubscriber<MSG_TYPE> {                 \
    public:                                                                              \
        explicit MarshalSubscriber_##TAG(const rclcpp::NodeOptions & options)            \
        : MarshalSubscriber<MSG_TYPE>(options) {}                                        \
    };                                                                                   \
    }                                                                                    \
    RCLCPP_COMPONENTS_REGISTER_NODE(latency_tests_marshal::MarshalPublisher_##TAG)       \
    RCLCPP_COMPONENTS_REGISTER_NODE(latency_tests_marshal::MarshalForwarder_##TAG)       \
    RCLCPP_COMPONENTS_REGISTER_NODE(latency_tests_marshal::MarshalSubscriber_##TAG)

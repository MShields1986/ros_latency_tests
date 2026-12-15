// Publisher, forwarder and subscriber for the Marshal transport. They have the same parameters, the
// same LatencyRecord reports and the same header correlation as latency_tests::LatencyPublisher,
// LatencyForwarder and LatencySubscriber. But each chain hop is a Marshal message through Zenoh, and
// does not go through the RMW:
//   publisher:  put the stamp in the rosidl C message, build the Marshal message in a buffer, send it
//   forwarder:  deliver, record, publish the same bytes again (no copy)
//   subscriber: deliver, record
// The "deliver" step verifies the message. In copy mode, it also decodes the message. This step runs on
// an executor thread (SampleWaitable), the same as the subscription callbacks of an RMW.
//
// CAUTION: in "inplace" mode, the receiver reads only the header. It does not read the payload. Thus the
// result is the minimum latency, and not the latency of a subscriber that reads all the data.
#pragma once

#include <memory>
#include <string>

#include "rclcpp/rclcpp.hpp"
#include "rosidl_runtime_cpp/traits.hpp"
#include "latency_tests_msgs/msg/latency_record.hpp"

#include "latency_tests/payload_traits.hpp"
#include "latency_tests_marshal/marshal_common.hpp"

namespace latency_tests_marshal
{

namespace detail
{
template <typename MsgT>
std::size_t cdr_size(const MsgT & msg)
{
    rclcpp::Serialization<MsgT> serializer;
    rclcpp::SerializedMessage serialized;
    serializer.serialize_message(&msg, &serialized);
    return serialized.size();
}

inline rclcpp::QoS records_qos()
{
    rclcpp::QoS q(rclcpp::KeepLast(10000));
    q.reliable();
    return q;
}
constexpr size_t kChainDepth = 100;  // the RMW chain uses KeepLast(100)
}  // namespace detail

template <typename MsgT>
class MarshalPublisher : public rclcpp::Node
{
public:
    explicit MarshalPublisher(const rclcpp::NodeOptions & options)
    : rclcpp::Node("latency_publisher", options),
      codec_(rosidl_generator_traits::name<MsgT>())
    {
        pipeline_id_    = this->declare_parameter<std::string>("pipeline_id", "run");
        message_type_   = this->declare_parameter<std::string>("message_type", "unknown");
        output_topic_   = this->declare_parameter<std::string>("output_topic", "/chain/hop_0");
        records_topic_  = this->declare_parameter<std::string>("records_topic", "/latency/records");
        node_index_     = this->declare_parameter<int>("node_index", 0);
        const int requested_payload = this->declare_parameter<int>("payload_bytes", 1024);
        publish_rate_hz_ = this->declare_parameter<double>("publish_rate_hz", 100.0);
        const double warmup_s = this->declare_parameter<double>("warmup_s", 2.0);

        pub_ = std::make_unique<ChainPublisher>(output_topic_);
        records_pub_ = this->create_publisher<latency_tests_msgs::msg::LatencyRecord>(
            records_topic_, detail::records_qos());

        // Same template content as the RMW services. Convert it one time to the rosidl C struct.
        MsgT cpp_template;
        latency_tests::payload_traits<MsgT>::fill(cpp_template, static_cast<std::size_t>(requested_payload));
        actual_payload_bytes_ = detail::cdr_size(cpp_template);  // same value as the RMW runs, so that the plots put the runs in the same group
        c_msg_ = cpp_to_c_message(cpp_template, codec_);
        {
            auto [buf, len] = codec_.encode(c_msg_);
            marshal_bytes_ = len;
            std::free(buf);
        }

        const auto period = std::chrono::duration<double>(1.0 / publish_rate_hz_);
        start_timer_ = this->create_wall_timer(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(warmup_s)),
            [this, period]() {
                start_timer_->cancel();
                timer_ = this->create_wall_timer(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(period),
                    std::bind(&MarshalPublisher::tick, this));
            });

        RCLCPP_INFO(this->get_logger(),
            "MarshalPublisher[%s] -> %s @ %.1f Hz, payload=%zu B as CDR, %zu B as Marshal (requested %d B)",
            message_type_.c_str(), output_topic_.c_str(), publish_rate_hz_,
            actual_payload_bytes_, marshal_bytes_, requested_payload);
    }
    ~MarshalPublisher() override { rosmarshal_msg_destroy(codec_.ts_intro(), c_msg_); }

private:
    void tick()
    {
        const rclcpp::Time t_now = this->now();
        set_c_header(codec_, c_msg_, t_now, pipeline_id_, seq_);
        auto [buf, len] = codec_.encode(c_msg_);
        pub_->put_owned(buf, len);

        latency_tests_msgs::msg::LatencyRecord rec;
        rec.pipeline_id = pipeline_id_;
        rec.seq = seq_;
        rec.node_index = node_index_;
        rec.node_role = "publisher";
        rec.message_type = message_type_;
        rec.payload_bytes = static_cast<uint32_t>(actual_payload_bytes_);
        rec.t_origin = t_now;
        rec.t_observed = t_now;
        records_pub_->publish(rec);
        ++seq_;
    }

    MarshalCodec codec_;
    void * c_msg_{nullptr};
    std::string pipeline_id_, message_type_, output_topic_, records_topic_;
    int         node_index_{0};
    std::size_t actual_payload_bytes_{0}, marshal_bytes_{0};
    double      publish_rate_hz_{100.0};
    uint64_t    seq_{0};
    std::unique_ptr<ChainPublisher> pub_;
    rclcpp::Publisher<latency_tests_msgs::msg::LatencyRecord>::SharedPtr records_pub_;
    rclcpp::TimerBase::SharedPtr start_timer_, timer_;
};

// Base class of the forwarder and the subscriber.
template <typename MsgT>
class MarshalReceiverNode : public rclcpp::Node
{
protected:
    MarshalReceiverNode(const std::string & name, const std::string & role, int default_index,
                        const rclcpp::NodeOptions & options)
    : rclcpp::Node(name, options), role_(role),
      codec_(rosidl_generator_traits::name<MsgT>())
    {
        pipeline_id_   = this->declare_parameter<std::string>("pipeline_id", "run");
        message_type_  = this->declare_parameter<std::string>("message_type", "unknown");
        input_topic_   = this->declare_parameter<std::string>("input_topic", "/chain/hop_in");
        records_topic_ = this->declare_parameter<std::string>("records_topic", "/latency/records");
        node_index_    = this->declare_parameter<int>("node_index", default_index);
        payload_bytes_ = this->declare_parameter<int>("payload_bytes", 0);
        const std::string mode = this->declare_parameter<std::string>("marshal_read", "inplace");
        receiver_ = std::make_unique<Receiver>(codec_, parse_read_mode(mode));
        records_pub_ = this->create_publisher<latency_tests_msgs::msg::LatencyRecord>(
            records_topic_, detail::records_qos());
    }

    void start(const std::string & extra)
    {
        sub_ = std::make_unique<ChainSubscription>(*this, input_topic_, detail::kChainDepth,
            [this](const z_loaned_sample_t * s) { this->on_sample(s); });
        RCLCPP_INFO(this->get_logger(), "Marshal%s[%d] <- %s%s (marshal_read=%s)",
            role_ == "subscriber" ? "Subscriber" : "Forwarder", node_index_, input_topic_.c_str(),
            extra.c_str(), this->get_parameter("marshal_read").as_string().c_str());
    }

    virtual void after_record(const z_loaned_sample_t *) {}

private:
    void on_sample(const z_loaned_sample_t * sample)
    {
        const z_loaned_bytes_t * payload = z_sample_payload(sample);
        Correlation c;
        bool ok;
        {
            PayloadView view(payload);
            ok = receiver_->deliver(view.data, view.len, c);
        }
        const rclcpp::Time t_now = this->now();
        if (!ok) {
            RCLCPP_ERROR_THROTTLE(this->get_logger(), *this->get_clock(), 1000, "Marshal message failed verification");
            return;
        }
        latency_tests_msgs::msg::LatencyRecord rec;
        rec.pipeline_id = pipeline_id_;
        rec.seq = c.seq ? *c.seq : local_seq_++;
        rec.node_index = node_index_;
        rec.node_role = role_;
        rec.message_type = message_type_;
        rec.payload_bytes = static_cast<uint32_t>(payload_bytes_);
        rec.t_origin = c.origin ? *c.origin : t_now;
        rec.t_observed = t_now;
        records_pub_->publish(rec);
        after_record(sample);
        receiver_->release();
    }

    std::string role_;
    MarshalCodec codec_;
    std::unique_ptr<Receiver> receiver_;
    std::unique_ptr<ChainSubscription> sub_;

protected:
    std::string pipeline_id_, message_type_, input_topic_, records_topic_;
    int      node_index_{0};
    int      payload_bytes_{0};
    uint64_t local_seq_{0};
    rclcpp::Publisher<latency_tests_msgs::msg::LatencyRecord>::SharedPtr records_pub_;
};

template <typename MsgT>
class MarshalForwarder : public MarshalReceiverNode<MsgT>
{
public:
    explicit MarshalForwarder(const rclcpp::NodeOptions & options)
    : MarshalReceiverNode<MsgT>("latency_forwarder", "forwarder", 1, options)
    {
        output_topic_ = this->template declare_parameter<std::string>("output_topic", "/chain/hop_out");
        pub_ = std::make_unique<ChainPublisher>(output_topic_);
        this->start(" -> " + output_topic_);
    }

private:
    // It is not necessary to encode a Marshal message again. Send the received bytes with no changes.
    void after_record(const z_loaned_sample_t * sample) override { pub_->put_shared(z_sample_payload(sample)); }
    std::string output_topic_;
    std::unique_ptr<ChainPublisher> pub_;
};

template <typename MsgT>
class MarshalSubscriber : public MarshalReceiverNode<MsgT>
{
public:
    explicit MarshalSubscriber(const rclcpp::NodeOptions & options)
    : MarshalReceiverNode<MsgT>("latency_subscriber", "subscriber", 99, options)
    {
        this->start("");
    }
};

}  // namespace latency_tests_marshal

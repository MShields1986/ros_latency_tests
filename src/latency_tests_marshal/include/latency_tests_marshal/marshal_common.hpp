// Common code for the Marshal transport:
// - One Zenoh session for each process. rmw_zenoh has one session for each context.
// - A Marshal codec for each message type. The code generates it from rosidl introspection data.
// - The conversion of the C++ template message into its rosidl C struct. This occurs one time only.
// - An rclcpp Waitable that gives the received samples to the executor. Thus the user callbacks run
//   on executor threads and not on Zenoh threads, the same as with rmw_zenoh.
#pragma once

#include <dlfcn.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <zenoh.h>

#include "rclcpp/rclcpp.hpp"
#include "rclcpp/serialization.hpp"
#include "rclcpp/serialized_message.hpp"
#include "rmw/rmw.h"
#include "rosidl_runtime_c/string_functions.h"
#include "rosidl_typesupport_introspection_c/field_types.h"
#include "rosidl_typesupport_introspection_c/message_introspection.h"
#include "std_msgs/msg/detail/header__struct.h"

#include "latency_tests_marshal/rosmarshal.h"
#include "marshal_inbuffer.h"

namespace latency_tests_marshal
{

// --------------------------------------------------------------------------------------------
// Zenoh session (one for the process). All chain nodes are in one container process. Thus Zenoh
// delivers the samples locally, by reference. It does the same for the rmw_zenoh nodes in a process.
// --------------------------------------------------------------------------------------------
class ZenohSession
{
public:
    static ZenohSession & instance()
    {
        static ZenohSession s;
        return s;
    }
    const z_loaned_session_t * loan() const { return z_loan(session_); }
    static std::string key_for(const std::string & topic)
    {
        std::string k = "latency_marshal";
        if (topic.empty() || topic.front() != '/') k += "/";
        return k + topic;
    }

private:
    ZenohSession()
    {
        z_owned_config_t cfg;
        z_config_default(&cfg);
        zc_config_insert_json5(z_loan_mut(cfg), "mode", "\"peer\"");
        zc_config_insert_json5(z_loan_mut(cfg), "listen/endpoints", "[]");
        zc_config_insert_json5(z_loan_mut(cfg), "connect/endpoints", "[]");
        zc_config_insert_json5(z_loan_mut(cfg), "scouting/multicast/enabled", "false");
        zc_config_insert_json5(z_loan_mut(cfg), "scouting/gossip/enabled", "false");
        if (z_open(&session_, z_move(cfg), nullptr) != Z_OK) {
            throw std::runtime_error("latency_tests_marshal: z_open failed");
        }
    }
    ~ZenohSession() { z_drop(z_move(session_)); }
    z_owned_session_t session_;
};

// --------------------------------------------------------------------------------------------
// Find the type support from the C++ message type ("pkg/msg/Type").
// --------------------------------------------------------------------------------------------
inline const rosidl_message_type_support_t * load_c_typesupport(
    const std::string & full_name, const std::string & typesupport)
{
    const auto s1 = full_name.find('/'), s2 = full_name.rfind('/');
    const std::string pkg = full_name.substr(0, s1), type = full_name.substr(s2 + 1);
    const std::string lib = "lib" + pkg + "__" + typesupport + ".so";
    void * h = dlopen(lib.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!h) throw std::runtime_error("latency_tests_marshal: cannot load " + lib + ": " + dlerror());
    const std::string sym = typesupport + "__get_message_type_support_handle__" + pkg + "__msg__" + type;
    auto fn = reinterpret_cast<const rosidl_message_type_support_t * (*)()>(dlsym(h, sym.c_str()));
    if (!fn) throw std::runtime_error("latency_tests_marshal: missing symbol " + sym);
    return fn();
}

// --------------------------------------------------------------------------------------------
// Codec for one message type. It contains the Marshal schema, the layout and schema handles, and the
// two transforms. The schema comes from introspection data, with the same generator as
// marshal_ros_compare.
// --------------------------------------------------------------------------------------------
class MarshalCodec
{
public:
    explicit MarshalCodec(const std::string & full_name)
    {
        ts_c_ = load_c_typesupport(full_name, "rosidl_typesupport_c");
        ts_intro_ = load_c_typesupport(full_name, "rosidl_typesupport_introspection_c");
        char * text = rosmarshal_schema(ts_intro_);
        if (!text) throw std::runtime_error("latency_tests_marshal: unsupported field types in " + full_name);
        schema_text_ = text;
        free(text);
        layout_ = marshal_parser_from_c_code(const_cast<char *>(schema_text_.c_str()), 0, TRUE);
        schema_ = marshal_parser_from_c_code(const_cast<char *>(schema_text_.c_str()), 0, FALSE);
        if (!layout_ || !schema_) throw std::runtime_error("latency_tests_marshal: Marshal rejected the schema for " + full_name);
        to_marshal_ = static_cast<MarshalInstructionCache *>(marshal_transform_create(layout_, schema_, TRUE, FALSE));
        to_c_ = static_cast<MarshalInstructionCache *>(marshal_transform_create(schema_, layout_, FALSE, TRUE));
        // offset of a top-level std_msgs/Header member, for the stamp and the correlation
        const auto * mm = static_cast<const rosidl_typesupport_introspection_c__MessageMembers *>(ts_intro_->data);
        for (uint32_t i = 0; i < mm->member_count_; ++i) {
            if (std::strcmp(mm->members_[i].name_, "header") == 0 &&
                mm->members_[i].type_id_ == rosidl_typesupport_introspection_c__ROS_TYPE_MESSAGE && !mm->members_[i].is_array_) {
                header_offset_ = mm->members_[i].offset_;
            }
        }
    }
    ~MarshalCodec()
    {
        marshal_transform_destroy(to_marshal_);
        marshal_transform_destroy(to_c_);
        marshal_handle_free(layout_);
        marshal_handle_free(schema_);
    }
    MarshalCodec(const MarshalCodec &) = delete;
    MarshalCodec & operator=(const MarshalCodec &) = delete;

    const rosidl_message_type_support_t * ts_c() const { return ts_c_; }
    const rosidl_message_type_support_t * ts_intro() const { return ts_intro_; }
    MarshalHandleHeader * layout() const { return layout_; }
    MarshalHandleHeader * schema() const { return schema_; }
    MarshalInstructionCache * to_marshal() const { return to_marshal_; }
    MarshalInstructionCache * to_c() const { return to_c_; }
    std::optional<size_t> header_offset() const { return header_offset_; }

    // Build the Marshal message for c_msg in a new heap buffer that has a 64-byte alignment. The last
    // message gives the buffer size. If the message does not fit, build it one more time.
    // Return {buffer, bytes}. The caller must free the buffer.
    std::pair<uint8_t *, size_t> encode(const void * c_msg)
    {
        if (est_size_ == 0) est_size_ = marshal_handle_in_buffer_min_size(schema_) + MARSHAL_INBUFFER_MIN_PAD;
        size_t size = est_size_;
        for (int attempt = 0; attempt < 3; ++attempt) {
            uint8_t * buf = static_cast<uint8_t *>(std::aligned_alloc(64, (size + 63) & ~size_t(63)));
            MarshalHandleHeader stack, * h = marshal_handle_create_in_buffer(&stack, schema_, buf, size);
            if (!h || !marshal_transform(to_marshal_, layout_, h, static_cast<uint8 *>(const_cast<void *>(c_msg)), nullptr)) {
                std::free(buf);
                throw std::runtime_error("latency_tests_marshal: Marshal in-buffer transform failed");
            }
            const size_t next = marshal_handle_in_buffer_next_size(h);
            const size_t used = marshal_handle_in_buffer_finish(h);
            if (used != 0) {
                est_size_ = next;
                marshal_handle_free(h);
                return {buf, used};
            }
            size = marshal_handle_in_buffer_retry_size(h);
            marshal_handle_free(h);
            std::free(buf);
        }
        throw std::runtime_error("latency_tests_marshal: Marshal in-buffer build did not converge");
    }

private:
    const rosidl_message_type_support_t * ts_c_{nullptr};
    const rosidl_message_type_support_t * ts_intro_{nullptr};
    std::string schema_text_;
    MarshalHandleHeader * layout_{nullptr};
    MarshalHandleHeader * schema_{nullptr};
    MarshalInstructionCache * to_marshal_{nullptr};
    MarshalInstructionCache * to_c_{nullptr};
    std::optional<size_t> header_offset_;
    size_t est_size_{0};
};

// Make the rosidl C struct that has the same content as a C++ message. The active RMW serializes the
// C++ message, then deserializes it into the C type support. This occurs one time, at the start.
template <typename MsgT>
void * cpp_to_c_message(const MsgT & cpp, const MarshalCodec & codec)
{
    rclcpp::Serialization<MsgT> ser;
    size_t cap;
    {
        rclcpp::SerializedMessage probe;
        ser.serialize_message(&cpp, &probe);
        cap = probe.size() + 64;
    }
    // Serializers do not initialize the alignment pads. Set the two buffers to zero before the comparison.
    rclcpp::SerializedMessage bytes(cap);
    std::memset(bytes.get_rcl_serialized_message().buffer, 0, cap);
    ser.serialize_message(&cpp, &bytes);
    void * c_msg = rosmarshal_msg_create(codec.ts_intro());
    if (rmw_deserialize(&bytes.get_rcl_serialized_message(), codec.ts_c(), c_msg) != RMW_RET_OK) {
        rosmarshal_msg_destroy(codec.ts_intro(), c_msg);
        throw std::runtime_error("latency_tests_marshal: rmw_deserialize into the C message failed");
    }
    // make sure that the C message and the C++ message serialize to the same bytes
    rcutils_uint8_array_t check = rmw_get_zero_initialized_serialized_message();
    rcutils_allocator_t alloc = rcutils_get_default_allocator();
    rmw_serialized_message_init(&check, cap, &alloc);
    std::memset(check.buffer, 0, cap);
    const bool same = rmw_serialize(c_msg, codec.ts_c(), &check) == RMW_RET_OK &&
        check.buffer_length == bytes.size() &&
        std::memcmp(check.buffer, bytes.get_rcl_serialized_message().buffer, bytes.size()) == 0;
    const size_t c_len = check.buffer_length;
    rmw_serialized_message_fini(&check);
    if (!same) {
        rosmarshal_msg_destroy(codec.ts_intro(), c_msg);
        throw std::runtime_error("latency_tests_marshal: C message does not match the C++ message (" +
                                 std::to_string(c_len) + " vs " + std::to_string(bytes.size()) + " bytes)");
    }
    return c_msg;
}

// Set the stamp and the correlation in the header of the C message (same method as payload_traits).
inline void set_c_header(const MarshalCodec & codec, void * c_msg, const rclcpp::Time & t,
                         const std::string & pipeline_id, uint64_t seq)
{
    if (!codec.header_offset()) return;
    auto * hdr = reinterpret_cast<std_msgs__msg__Header *>(static_cast<uint8_t *>(c_msg) + *codec.header_offset());
    const int64_t ns = t.nanoseconds();
    hdr->stamp.sec = static_cast<int32_t>(ns / 1000000000);
    hdr->stamp.nanosec = static_cast<uint32_t>(ns % 1000000000);
    const std::string frame = pipeline_id + ":" + std::to_string(seq);
    rosidl_runtime_c__String__assign(&hdr->frame_id, frame.c_str());
}

struct Correlation
{
    std::optional<uint64_t> seq;
    std::optional<rclcpp::Time> origin;
};
inline std::optional<uint64_t> seq_from_frame(const char * f)
{
    if (!f) return std::nullopt;
    const char * colon = std::strchr(f, ':');
    if (!colon) return std::nullopt;
    char * end = nullptr;
    const unsigned long long v = std::strtoull(colon + 1, &end, 10);
    if (end == colon + 1) return std::nullopt;
    return static_cast<uint64_t>(v);
}
// Read the header directly from a Marshal message.
inline Correlation correlation_in_place(const MarshalCodec & codec, MarshalHandleHeader * h)
{
    Correlation c;
    if (!codec.header_offset()) return c;
    MarshalAccessReturnCode rc;
    const MarshalAllocationID hdr = marshal_pointer_root_get(h, const_cast<char *>("header"), &rc);
    const MarshalAllocationID st = marshal_pointer_get(h, hdr, const_cast<char *>("stamp"), &rc);
    const int32_t sec = marshal_int32_get(h, st, const_cast<char *>("sec"), 0, nullptr);
    const uint32_t nsec = marshal_uint32_get(h, st, const_cast<char *>("nanosec"), 0, nullptr);
    c.origin = rclcpp::Time(sec, nsec, RCL_ROS_TIME);
    c.seq = seq_from_frame(marshal_text_index_get(h, hdr, 0, const_cast<char *>("frame_id"), nullptr, nullptr));
    return c;
}
// Read the header from a decoded C message.
inline Correlation correlation_from_c(const MarshalCodec & codec, const void * c_msg)
{
    Correlation c;
    if (!codec.header_offset()) return c;
    const auto * hdr = reinterpret_cast<const std_msgs__msg__Header *>(static_cast<const uint8_t *>(c_msg) + *codec.header_offset());
    c.origin = rclcpp::Time(hdr->stamp.sec, hdr->stamp.nanosec, RCL_ROS_TIME);
    c.seq = seq_from_frame(hdr->frame_id.data);
    return c;
}

// --------------------------------------------------------------------------------------------
// Waitable: Zenoh callback -> queue with a maximum size -> guard condition -> executor thread.
// --------------------------------------------------------------------------------------------
class SampleWaitable : public rclcpp::Waitable
{
public:
    using Handler = std::function<void(const z_loaned_sample_t *)>;

    SampleWaitable(rclcpp::Context::SharedPtr context, size_t depth, Handler handler)
    : gc_(context), depth_(depth), handler_(std::move(handler)) {}

    ~SampleWaitable() override
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto & s : queue_) z_drop(z_move(s));
    }

    // Zenoh calls this function on a Zenoh thread.
    void push(const z_loaned_sample_t * sample)
    {
        {
            std::lock_guard<std::mutex> lk(mu_);
            z_owned_sample_t s;
            z_sample_clone(&s, sample);
            queue_.push_back(s);
            if (queue_.size() > depth_) {  // KeepLast(depth)
                z_drop(z_move(queue_.front()));
                queue_.pop_front();
            }
        }
        gc_.trigger();
    }

    size_t get_number_of_ready_guard_conditions() override { return 1; }
    void add_to_wait_set(rcl_wait_set_t & wait_set) override { gc_.add_to_wait_set(wait_set); }
    bool is_ready(const rcl_wait_set_t &) override
    {
        std::lock_guard<std::mutex> lk(mu_);
        return !queue_.empty();
    }
    std::shared_ptr<void> take_data() override
    {
        std::shared_ptr<z_owned_sample_t> out;
        bool more = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (queue_.empty()) return nullptr;
            out = std::shared_ptr<z_owned_sample_t>(new z_owned_sample_t(queue_.front()),
                [](z_owned_sample_t * p) { z_drop(z_move(*p)); delete p; });
            queue_.pop_front();
            more = !queue_.empty();
        }
        if (more) gc_.trigger();
        return out;
    }
    std::shared_ptr<void> take_data_by_entity_id(size_t) override { return take_data(); }
    void execute(const std::shared_ptr<void> & data) override
    {
        if (!data) return;
        auto * s = static_cast<z_owned_sample_t *>(data.get());
        handler_(z_loan(*s));
    }
    void set_on_ready_callback(std::function<void(size_t, int)> callback) override
    {
        gc_.set_on_trigger_callback([callback](size_t n) { callback(n, 0); });
    }
    void clear_on_ready_callback() override { gc_.set_on_trigger_callback(nullptr); }
    std::vector<std::shared_ptr<rclcpp::TimerBase>> get_timers() const override { return {}; }

private:
    rclcpp::GuardCondition gc_;
    size_t depth_;
    Handler handler_;
    std::mutex mu_;
    std::deque<z_owned_sample_t> queue_;
};

// A Zenoh subscriber that puts samples into a SampleWaitable. The node contains the SampleWaitable.
class ChainSubscription
{
public:
    ChainSubscription(rclcpp::Node & node, const std::string & topic, size_t depth, SampleWaitable::Handler handler)
    {
        waitable_ = std::make_shared<SampleWaitable>(node.get_node_base_interface()->get_context(), depth, std::move(handler));
        node.get_node_waitables_interface()->add_waitable(waitable_, nullptr);
        z_view_keyexpr_t ke;
        const std::string key = ZenohSession::key_for(topic);
        z_view_keyexpr_from_str(&ke, key.c_str());
        z_owned_closure_sample_t cb;
        z_closure(&cb, &ChainSubscription::on_sample, nullptr, waitable_.get());
        if (z_declare_subscriber(ZenohSession::instance().loan(), &sub_, z_loan(ke), z_move(cb), nullptr) != Z_OK) {
            throw std::runtime_error("latency_tests_marshal: z_declare_subscriber failed for " + key);
        }
    }
    ~ChainSubscription() { z_drop(z_move(sub_)); }

private:
    static void on_sample(z_loaned_sample_t * sample, void * ctx) { static_cast<SampleWaitable *>(ctx)->push(sample); }
    std::shared_ptr<SampleWaitable> waitable_;
    z_owned_subscriber_t sub_;
};

class ChainPublisher
{
public:
    explicit ChainPublisher(const std::string & topic)
    {
        key_ = ZenohSession::key_for(topic);
        z_view_keyexpr_t ke;
        z_view_keyexpr_from_str(&ke, key_.c_str());
        if (z_declare_publisher(ZenohSession::instance().loan(), &pub_, z_loan(ke), nullptr) != Z_OK) {
            throw std::runtime_error("latency_tests_marshal: z_declare_publisher failed for " + key_);
        }
    }
    ~ChainPublisher() { z_drop(z_move(pub_)); }
    // This function becomes the owner of buf. Zenoh frees buf when there are no more references.
    void put_owned(uint8_t * buf, size_t len)
    {
        z_owned_bytes_t payload;
        z_bytes_from_buf(&payload, buf, len, [](void * data, void *) { std::free(data); }, nullptr);
        z_publisher_put(z_loan(pub_), z_move(payload), nullptr);
    }
    // Publish the received bytes again. This does not copy them, because the messages share the buffer.
    void put_shared(const z_loaned_bytes_t * bytes)
    {
        z_owned_bytes_t payload;
        z_bytes_clone(&payload, bytes);
        z_publisher_put(z_loan(pub_), z_move(payload), nullptr);
    }

private:
    std::string key_;
    z_owned_publisher_t pub_;
};

// Contiguous view of a received payload. For local delivery, this is the buffer of the publisher.
struct PayloadView
{
    const uint8_t * data{nullptr};
    size_t len{0};
    z_owned_slice_t owned;
    bool owned_used{false};
    explicit PayloadView(const z_loaned_bytes_t * p)
    {
        z_view_slice_t view;
        if (z_bytes_get_contiguous_view(p, &view) == Z_OK) {
            data = z_slice_data(z_view_slice_loan(&view));
            len = z_slice_len(z_view_slice_loan(&view));
        } else {
            z_bytes_to_slice(p, &owned);
            owned_used = true;
            data = z_slice_data(z_loan(owned));
            len = z_slice_len(z_loan(owned));
        }
    }
    ~PayloadView() { if (owned_used) z_drop(z_move(owned)); }
    PayloadView(const PayloadView &) = delete;
    PayloadView & operator=(const PayloadView &) = delete;
};

enum class ReadMode { InPlace, Copy };
inline ReadMode parse_read_mode(const std::string & s)
{
    if (s == "inplace") return ReadMode::InPlace;
    if (s == "copy") return ReadMode::Copy;
    throw std::runtime_error("latency_tests_marshal: marshal_read must be 'inplace' or 'copy', got '" + s + "'");
}

// Code that the forwarder and the subscriber use to receive a message. It puts a verified static handle
// on the received bytes (in place). In copy mode, it also decodes the message into a rosidl C message.
// An RMW does the same before the user callback. The code returns the correlation from the message.
class Receiver
{
public:
    Receiver(MarshalCodec & codec, ReadMode mode) : codec_(codec), mode_(mode)
    {
        if (mode_ == ReadMode::Copy) c_msg_ = std::calloc(1, rosmarshal_msg_size(codec_.ts_intro()));
    }
    ~Receiver() { release(); std::free(c_msg_); }
    Receiver(const Receiver &) = delete;
    Receiver & operator=(const Receiver &) = delete;

    // Return false if the verification or the decode step was not successful.
    bool deliver(const uint8_t * data, size_t len, Correlation & out)
    {
        MarshalHandleHeader stack;
        MarshalHandleHeader * h = marshal_handle_create_static(&stack, const_cast<uint8 *>(data), len, MARSHAL_VL_VERIFY_SILENT);
        if (!h) return false;
        if (mode_ == ReadMode::InPlace) {
            out = correlation_in_place(codec_, h);
            return true;
        }
        if (!marshal_transform(codec_.to_c(), h, codec_.layout(), nullptr, static_cast<uint8 *>(c_msg_))) return false;
        out = correlation_from_c(codec_, c_msg_);
        decoded_ = true;
        return true;
    }
    // Free the memory of the decoded copy. Call this after the callback, when an RMW also frees the message.
    void release()
    {
        if (decoded_) rosmarshal_msg_fini_keep(codec_.ts_intro(), c_msg_);
        decoded_ = false;
    }

private:
    MarshalCodec & codec_;
    ReadMode mode_;
    void * c_msg_{nullptr};
    bool decoded_{false};
};

}  // namespace latency_tests_marshal

#include "LocalMqttBroker.hpp"
#include "GUI_App.hpp"
#include "DeviceManager.hpp"
#include "DeviceCore/DevManager.h"

#include <boost/log/trivial.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {
namespace GUI {

// ============================================================================
// MQTT 3.1.1 packet type constants
// ============================================================================
namespace MqttPkt {
    constexpr uint8_t CONNECT     = 1;
    constexpr uint8_t CONNACK     = 2;
    constexpr uint8_t PUBLISH     = 3;
    constexpr uint8_t PUBACK      = 4;
    constexpr uint8_t SUBSCRIBE   = 8;
    constexpr uint8_t SUBACK      = 9;
    constexpr uint8_t UNSUBSCRIBE = 10;
    constexpr uint8_t UNSUBACK    = 11;
    constexpr uint8_t PINGREQ     = 12;
    constexpr uint8_t PINGRESP    = 13;
    constexpr uint8_t DISCONNECT  = 14;
} // namespace MqttPkt

// ============================================================================
// Topic wildcard matching  (MQTT 3.1.1 §4.7)
// ============================================================================
static bool topic_matches(const std::string& filter, const std::string& topic)
{
    if (filter == topic) return true;
    if (filter == "#")   return true;

    const char* f = filter.c_str();
    const char* t = topic.c_str();

    while (*f && *t) {
        if (*f == '#') return true;
        if (*f == '+') {
            while (*t && *t != '/') ++t;
            ++f;
        } else if (*f == *t) {
            ++f; ++t;
        } else {
            return false;
        }
    }
    if (*f == '#' || (f[0] == '/' && f[1] == '#')) return true;
    return *f == '\0' && *t == '\0';
}

// ============================================================================
// Binary helpers (big-endian)
// ============================================================================
static void push_u16(std::vector<uint8_t>& buf, uint16_t v)
{
    buf.push_back(static_cast<uint8_t>(v >> 8));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

static void push_mqtt_string(std::vector<uint8_t>& buf, const std::string& s)
{
    push_u16(buf, static_cast<uint16_t>(s.size()));
    buf.insert(buf.end(), s.begin(), s.end());
}

static void encode_remaining_length(std::vector<uint8_t>& buf, uint32_t len)
{
    do {
        uint8_t b = len & 0x7F;
        len >>= 7;
        if (len) b |= 0x80;
        buf.push_back(b);
    } while (len);
}

static uint16_t read_u16(const uint8_t*& p, const uint8_t* end)
{
    if (p + 2 > end) return 0;
    uint16_t v = (static_cast<uint16_t>(p[0]) << 8) | p[1];
    p += 2;
    return v;
}

static std::string read_mqtt_string(const uint8_t*& p, const uint8_t* end)
{
    uint16_t len = read_u16(p, end);
    if (p + len > end) return {};
    std::string s(reinterpret_cast<const char*>(p), len);
    p += len;
    return s;
}

// ============================================================================
// MqttSession — one TCP connection from a local MQTT client
// ============================================================================
struct LocalMqttBroker::MqttSession
    : public std::enable_shared_from_this<MqttSession>
{
    explicit MqttSession(boost::asio::ip::tcp::socket s, LocalMqttBroker* broker)
        : m_socket(std::move(s)), m_broker(broker)
    {}

    void start() { do_read(); }

    // Publish a packet to this client (QoS 0, no retain, no dup).
    void publish_message(const std::string& topic, const std::string& payload)
    {
        std::vector<uint8_t> pkt;
        pkt.push_back(MqttPkt::PUBLISH << 4);
        encode_remaining_length(pkt, 2 + topic.size() + payload.size());
        push_mqtt_string(pkt, topic);
        pkt.insert(pkt.end(), payload.begin(), payload.end());
        async_send(std::move(pkt));
    }

    std::string m_client_id;

private:
    // -----------------------------------------------------------------------
    // Async read loop
    // -----------------------------------------------------------------------
    void do_read()
    {
        auto self = shared_from_this();
        m_socket.async_read_some(
            boost::asio::buffer(m_tmp, sizeof(m_tmp)),
            [self](boost::system::error_code ec, std::size_t n) {
                if (ec) {
                    self->m_broker->unsubscribe_all(self);
                    return;
                }
                self->m_buf.insert(self->m_buf.end(), self->m_tmp, self->m_tmp + n);
                self->process_buffer();
                self->do_read();
            });
    }

    // -----------------------------------------------------------------------
    // Packet framing: try to extract complete MQTT packets from m_buf
    // -----------------------------------------------------------------------
    void process_buffer()
    {
        while (true) {
            if (m_buf.size() < 2) break;

            // Decode variable-length remaining-length field (1–4 bytes, start at offset 1)
            size_t   pos        = 1;
            uint32_t remaining  = 0;
            uint32_t multiplier = 1;
            bool     length_ok  = false;

            while (pos < m_buf.size() && pos < 5) {
                uint8_t b = m_buf[pos++];
                remaining += (b & 0x7F) * multiplier;
                multiplier <<= 7;
                if (!(b & 0x80)) { length_ok = true; break; }
            }
            if (!length_ok) break;

            size_t total = pos + remaining;
            if (m_buf.size() < total) break; // wait for the rest

            uint8_t        fixed_byte = m_buf[0];
            uint8_t        pkt_type   = (fixed_byte >> 4) & 0x0F;
            uint8_t        pkt_flags  = fixed_byte & 0x0F;
            const uint8_t* payload    = m_buf.data() + pos;

            dispatch_packet(pkt_type, pkt_flags, payload, static_cast<uint32_t>(remaining));

            m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<ptrdiff_t>(total));
        }
    }

    // -----------------------------------------------------------------------
    // Packet dispatch
    // -----------------------------------------------------------------------
    void dispatch_packet(uint8_t type, uint8_t flags,
                         const uint8_t* payload, uint32_t payload_len)
    {
        const uint8_t* end = payload + payload_len;

        switch (type) {

        // ------------------------------------------------------------------
        case MqttPkt::CONNECT: {
            const uint8_t* p = payload;
            /* protocol_name  */ read_mqtt_string(p, end);
            if (p >= end) break;
            /* protocol_level */ ++p;
            if (p >= end) break;
            /* connect_flags  */ ++p;
            if (p + 2 > end) break;
            /* keepalive      */ p += 2;
            m_client_id = read_mqtt_string(p, end);
            BOOST_LOG_TRIVIAL(info) << "mqtt_broker: CONNECT client=" << m_client_id;
            send_connack(0x00);
            break;
        }

        // ------------------------------------------------------------------
        case MqttPkt::SUBSCRIBE: {
            const uint8_t*        p       = payload;
            uint16_t              pkt_id  = read_u16(p, end);
            std::vector<uint8_t>  rc_list;

            while (p < end) {
                std::string topic = read_mqtt_string(p, end);
                if (p >= end) break;
                ++p; // requested QoS (ignored — we always grant QoS 0)
                if (!topic.empty()) {
                    m_broker->subscribe(topic, weak_from_this());
                    rc_list.push_back(0x00); // success, QoS 0
                    BOOST_LOG_TRIVIAL(info) << "mqtt_broker: SUBSCRIBE topic=" << topic
                                            << " client=" << m_client_id;
                }
            }
            send_suback(pkt_id, rc_list);
            break;
        }

        // ------------------------------------------------------------------
        case MqttPkt::UNSUBSCRIBE: {
            const uint8_t* p      = payload;
            uint16_t       pkt_id = read_u16(p, end);
            while (p < end) {
                std::string topic = read_mqtt_string(p, end);
                m_broker->unsubscribe(topic, shared_from_this());
            }
            async_send({static_cast<uint8_t>(MqttPkt::UNSUBACK << 4), 2,
                        static_cast<uint8_t>(pkt_id >> 8),
                        static_cast<uint8_t>(pkt_id & 0xFF)});
            break;
        }

        // ------------------------------------------------------------------
        case MqttPkt::PUBLISH: {
            const uint8_t* p   = payload;
            uint8_t        qos = (flags >> 1) & 0x03;

            std::string topic = read_mqtt_string(p, end);
            uint16_t    pkt_id = 0;
            if (qos > 0) {
                pkt_id = read_u16(p, end);
                send_puback(pkt_id);
            }
            std::string msg(reinterpret_cast<const char*>(p), end - p);

            BOOST_LOG_TRIVIAL(info) << "mqtt_broker: PUBLISH topic=" << topic
                                    << " len=" << msg.size()
                                    << " client=" << m_client_id;

            // Bridge: device/{dev_id}/request → real printer
            static const std::string kReqPfx = "device/";
            static const std::string kReqSfx = "/request";
            if (topic.size() > kReqPfx.size() + kReqSfx.size() &&
                topic.compare(0, kReqPfx.size(), kReqPfx) == 0 &&
                topic.compare(topic.size() - kReqSfx.size(), kReqSfx.size(), kReqSfx) == 0)
            {
                std::string dev_id = topic.substr(
                    kReqPfx.size(),
                    topic.size() - kReqPfx.size() - kReqSfx.size());
                wxGetApp().CallAfter([dev_id, msg] {
                    DeviceManager* dm = wxGetApp().getDeviceManager();
                    if (!dm) return;
                    MachineObject* obj = dm->get_my_machine(dev_id);
                    if (obj) {
                        try {
                            obj->publish_json(nlohmann::json::parse(msg));
                        } catch (...) {
                            BOOST_LOG_TRIVIAL(warning)
                                << "mqtt_broker: invalid JSON from client for " << dev_id;
                        }
                    }
                });
            } else {
                // Relay client→client (e.g., for multi-client setups)
                m_broker->publish_to_subscribers(topic, msg);
            }
            break;
        }

        // ------------------------------------------------------------------
        case MqttPkt::PINGREQ:
            async_send({static_cast<uint8_t>(MqttPkt::PINGRESP << 4), 0});
            break;

        // ------------------------------------------------------------------
        case MqttPkt::DISCONNECT:
            m_broker->unsubscribe_all(shared_from_this());
            {
                boost::system::error_code ec;
                m_socket.shutdown(boost::asio::ip::tcp::socket::shutdown_both, ec);
            }
            break;

        default:
            BOOST_LOG_TRIVIAL(warning) << "mqtt_broker: unknown packet type=" << (int)type;
            break;
        }
    }

    // -----------------------------------------------------------------------
    // Send helpers
    // -----------------------------------------------------------------------
    void send_connack(uint8_t return_code)
    {
        async_send({static_cast<uint8_t>(MqttPkt::CONNACK << 4), 2, 0x00, return_code});
    }

    void send_suback(uint16_t pkt_id, const std::vector<uint8_t>& return_codes)
    {
        std::vector<uint8_t> pkt;
        pkt.push_back(static_cast<uint8_t>(MqttPkt::SUBACK << 4));
        encode_remaining_length(pkt, 2 + return_codes.size());
        push_u16(pkt, pkt_id);
        pkt.insert(pkt.end(), return_codes.begin(), return_codes.end());
        async_send(std::move(pkt));
    }

    void send_puback(uint16_t pkt_id)
    {
        async_send({static_cast<uint8_t>(MqttPkt::PUBACK << 4), 2,
                    static_cast<uint8_t>(pkt_id >> 8),
                    static_cast<uint8_t>(pkt_id & 0xFF)});
    }

    void async_send(std::vector<uint8_t> data)
    {
        auto buf  = std::make_shared<std::vector<uint8_t>>(std::move(data));
        auto self = shared_from_this();
        boost::asio::async_write(
            m_socket, boost::asio::buffer(*buf),
            [self, buf](boost::system::error_code, std::size_t) {});
    }

    // -----------------------------------------------------------------------
    boost::asio::ip::tcp::socket m_socket;
    LocalMqttBroker*             m_broker;
    std::vector<uint8_t>         m_buf;
    uint8_t                      m_tmp[4096];
};

// ============================================================================
// LocalMqttBroker — public API
// ============================================================================

LocalMqttBroker& LocalMqttBroker::instance()
{
    static LocalMqttBroker s_instance;
    return s_instance;
}

void LocalMqttBroker::start(uint16_t port)
{
    if (m_running.load()) return;

    boost::system::error_code ec;
    boost::asio::ip::tcp::endpoint ep(boost::asio::ip::tcp::v4(), port);

    m_acceptor.open(ep.protocol(), ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "mqtt_broker: open failed: " << ec.message();
        return;
    }
    m_acceptor.set_option(boost::asio::ip::tcp::acceptor::reuse_address(true));
    m_acceptor.bind(ep, ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "mqtt_broker: bind port " << port
                                 << " failed: " << ec.message();
        m_acceptor.close();
        return;
    }
    m_acceptor.listen(boost::asio::socket_base::max_listen_connections, ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "mqtt_broker: listen failed: " << ec.message();
        m_acceptor.close();
        return;
    }

    m_guard = std::make_unique<
        boost::asio::executor_work_guard<boost::asio::io_context::executor_type>>(
        m_io.get_executor());
    m_running.store(true);
    // restart() re-arms the io_context after a previous stop() call.
    // On first run this is a no-op; on subsequent start()/stop()/start() cycles
    // it prevents run() from returning immediately.
    m_io.restart();
    do_accept();

    m_worker = boost::thread([this, port]() {
        BOOST_LOG_TRIVIAL(info) << "mqtt_broker: listening on port " << port;
        m_io.run();
        BOOST_LOG_TRIVIAL(info) << "mqtt_broker: io_context exited";
    });
}

void LocalMqttBroker::stop()
{
    if (!m_running.exchange(false)) return;

    boost::system::error_code ec;
    m_acceptor.close(ec);
    m_guard.reset();
    m_io.stop();

    if (m_worker.joinable()) m_worker.join();

    std::lock_guard<std::mutex> lk(m_sub_mutex);
    m_subscriptions.clear();
}

void LocalMqttBroker::do_accept()
{
    m_acceptor.async_accept(
        [this](boost::system::error_code ec, boost::asio::ip::tcp::socket socket) {
            if (ec) return;
            auto sess = std::make_shared<MqttSession>(std::move(socket), this);
            sess->start();
            do_accept();
        });
}

// -----------------------------------------------------------------------
// Subscription management (called from io thread via MqttSession)
// -----------------------------------------------------------------------
void LocalMqttBroker::subscribe(const std::string& topic,
                                 std::weak_ptr<MqttSession> session)
{
    std::lock_guard<std::mutex> lk(m_sub_mutex);
    m_subscriptions[topic].push_back(std::move(session));
}

void LocalMqttBroker::unsubscribe(const std::string& topic,
                                   std::shared_ptr<MqttSession> session)
{
    std::lock_guard<std::mutex> lk(m_sub_mutex);
    auto it = m_subscriptions.find(topic);
    if (it == m_subscriptions.end()) return;
    auto& vec = it->second;
    vec.erase(std::remove_if(vec.begin(), vec.end(),
                  [&session](const std::weak_ptr<MqttSession>& wp) {
                      return wp.expired() || wp.lock() == session;
                  }),
              vec.end());
}

void LocalMqttBroker::unsubscribe_all(std::shared_ptr<MqttSession> session)
{
    std::lock_guard<std::mutex> lk(m_sub_mutex);
    for (auto& [topic, vec] : m_subscriptions) {
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                      [&session](const std::weak_ptr<MqttSession>& wp) {
                          return wp.expired() || wp.lock() == session;
                      }),
                  vec.end());
    }
    BOOST_LOG_TRIVIAL(info) << "mqtt_broker: session disconnected client="
                            << session->m_client_id;
}

// -----------------------------------------------------------------------
// publish_to_subscribers — called on broker io thread
// -----------------------------------------------------------------------
void LocalMqttBroker::publish_to_subscribers(const std::string& topic,
                                              const std::string& payload)
{
    std::lock_guard<std::mutex> lk(m_sub_mutex);
    for (auto& [filter, sessions] : m_subscriptions) {
        if (!topic_matches(filter, topic)) continue;
        for (auto& wp : sessions) {
            if (auto sess = wp.lock())
                sess->publish_message(topic, payload);
        }
    }
}

// -----------------------------------------------------------------------
// forward_printer_message — called from wx main thread (BambuStudio callback)
// -----------------------------------------------------------------------
void LocalMqttBroker::forward_printer_message(const std::string& dev_id,
                                               const std::string& payload)
{
    // Guard against posting to a stopped io_context — post() would silently
    // discard the task if the io thread has already exited.
    if (!m_running.load()) return;

    std::string topic = "device/" + dev_id + "/report";
    // Post onto the broker's io thread to avoid locking from wx thread
    boost::asio::post(m_io, [this, topic, payload]() {
        publish_to_subscribers(topic, payload);
    });
}

} // namespace GUI
} // namespace Slic3r

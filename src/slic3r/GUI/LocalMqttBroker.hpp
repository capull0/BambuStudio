#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <boost/asio.hpp>
#include <boost/thread.hpp>

namespace Slic3r {
namespace GUI {

/**
 * LocalMqttBroker — minimal MQTT 3.1.1 broker for the local API proxy.
 *
 * Clients (OrcaSlicer, Panda Touch, Home Assistant, …) connect on port 8884
 * and communicate using the native Bambu MQTT topic schema:
 *
 *   device/{dev_id}/report   printer → clients  (status, AMS, …)
 *   device/{dev_id}/request  clients → printer  (pause, temp, gcode, …)
 *
 * The broker bridges inbound client PUBLISH on request topics to the real
 * printer via MachineObject::publish_json() (dispatched on the wx main thread).
 * Status messages received from BambuStudio are forwarded to all subscribed
 * clients via forward_printer_message().
 *
 * Supports MQTT packet types: CONNECT, SUBSCRIBE, UNSUBSCRIBE, PUBLISH
 * (QoS 0 and 1), PINGREQ, DISCONNECT.
 * Topic wildcards: + (single-level) and # (multi-level).
 */
class LocalMqttBroker {
public:
    static LocalMqttBroker& instance();

    void start(uint16_t port = 8884);
    void stop();
    bool is_started() const { return m_running.load(); }

    /**
     * Forward a raw JSON payload received from a real Bambu printer to every
     * local client subscribed to device/{dev_id}/report.  Thread-safe.
     */
    void forward_printer_message(const std::string& dev_id, const std::string& payload);

private:
    LocalMqttBroker() = default;
    ~LocalMqttBroker() { stop(); }

    // Non-copyable, non-movable singleton
    LocalMqttBroker(const LocalMqttBroker&)            = delete;
    LocalMqttBroker& operator=(const LocalMqttBroker&) = delete;

    struct MqttSession;

    void do_accept();

    // Called from MqttSession (on broker io thread)
    void subscribe(const std::string& topic, std::weak_ptr<MqttSession> session);
    void unsubscribe(const std::string& topic, std::shared_ptr<MqttSession> session);
    void unsubscribe_all(std::shared_ptr<MqttSession> session);
    void publish_to_subscribers(const std::string& topic, const std::string& payload);

    // filter → [sessions]
    std::map<std::string, std::vector<std::weak_ptr<MqttSession>>> m_subscriptions;
    std::mutex                                                      m_sub_mutex;

    boost::asio::io_context                                                                   m_io{1};
    std::unique_ptr<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> m_guard;
    boost::asio::ip::tcp::acceptor                                                            m_acceptor{m_io};
    boost::thread                                                                             m_worker;
    std::atomic_bool                                                                          m_running{false};
};

} // namespace GUI
} // namespace Slic3r

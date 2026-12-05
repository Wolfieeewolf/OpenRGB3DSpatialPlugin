// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QByteArray>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class QTcpServer;
class QTcpSocket;

namespace MovieSync
{

/** Plugin packet over OpenRGB's SDK server: "METHOD /path\n" + JSON body in, uint32 status +
    JSON out (the same requests and answers as the HTTP Script API). Used by the VLC scripts. */
constexpr std::uint32_t kSdkRequest = 10;

/** Loopback HTTP listener: GET /v1/health, GET /v1/catalog, POST /v1/effect, POST /v1/stream.
    Every Movie Sync effect has one; effects on the same port share one server, and each request
    reaches all of them (the catalog lists every effect's looks once). kSdkRequest packets reach
    every started listener, whatever its port. Main (GUI) thread only. */
class ScriptListener : public QObject
{
    Q_OBJECT
public:
    using EffectHandler = std::function<void(const std::string& effect_id,
                                             const std::string& edge,
                                             bool active)>;
    using CatalogJsonFn = std::function<std::string()>;
    /** POST /v1/stream body (JSON) from the browser extension: what is playing and where. */
    using StreamHandler = std::function<void(const std::string& json_body)>;
    void SetStreamHandler(StreamHandler fn) { on_stream_ = std::move(fn); }

    explicit ScriptListener(QObject* parent = nullptr);
    ~ScriptListener() override;

    bool Start(quint16 port, QString* error);
    void Stop();
    bool isListening() const;
    quint16 port() const { return port_; }

    void SetEffectHandler(EffectHandler fn) { on_effect_ = std::move(fn); }
    void SetCatalogJson(CatalogJsonFn fn) { catalog_json_ = std::move(fn); }

    /** A kSdkRequest packet (called on OpenRGB's SDK thread): runs the request on the started
        listener's thread and returns the reply (new[]; *size set), never null. */
    static unsigned char* HandleSdkRequest(const unsigned char* data, unsigned int* size);

private:
    static QByteArray httpResponse(int code, const char* status, const QByteArray& body,
                                   const char* content_type = "application/json");
    static void readSocket(QTcpSocket* socket, quint16 port);
    static void handleRequest(QTcpSocket* socket, quint16 port, const QByteArray& raw);

    struct Answer
    {
        int code;
        QByteArray body;
    };
    /** The API itself, shared by HTTP and the SDK packet: answered for every listener in `to`. */
    static Answer route(const std::vector<ScriptListener*>& to, const QByteArray& method,
                        const QByteArray& path, const QByteArray& body);

    bool listening_ = false;
    quint16 port_ = 27180;
    EffectHandler on_effect_;
    CatalogJsonFn catalog_json_;
    StreamHandler on_stream_;
};

} // namespace MovieSync

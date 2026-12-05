// SPDX-License-Identifier: GPL-2.0-or-later

#include "MovieSyncListener.h"

#include "PluginLog.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>

namespace MovieSync
{

static constexpr int kMaxHeaderBytes = 8 * 1024;
static constexpr int kMaxBodyBytes = 64 * 1024;

/* The started listener, which answers kSdkRequest packets. */
static std::mutex g_started_mutex;
static ScriptListener* g_started = nullptr;

static const char* statusText(int code)
{
    switch(code)
    {
        case 200:
            return "OK";
        case 400:
            return "Bad Request";
        case 404:
            return "Not Found";
        default:
            return "Error";
    }
}

ScriptListener::ScriptListener(QObject* parent)
    : QObject(parent)
{
}

ScriptListener::~ScriptListener()
{
    Stop();
}

bool ScriptListener::Start(quint16 port, QString* error)
{
    Stop();
    server_ = new QTcpServer(this);
    if(!server_->listen(QHostAddress::LocalHost, port))
    {
        if(error)
        {
            *error = server_->errorString();
        }
        delete server_;
        server_ = nullptr;
        return false;
    }
    port_ = server_->serverPort();
    connect(server_, &QTcpServer::newConnection, this, &ScriptListener::onNewConnection);
    std::lock_guard<std::mutex> lock(g_started_mutex);
    g_started = this;
    return true;
}

void ScriptListener::Stop()
{
    {
        std::lock_guard<std::mutex> lock(g_started_mutex);
        if(g_started == this)
        {
            g_started = nullptr;
        }
    }
    if(server_)
    {
        server_->close();
        server_->deleteLater();
        server_ = nullptr;
    }
}

bool ScriptListener::isListening() const
{
    return server_ && server_->isListening();
}

void ScriptListener::onNewConnection()
{
    while(server_ && server_->hasPendingConnections())
    {
        QTcpSocket* socket = server_->nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, this, &ScriptListener::onReadyRead);
        connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
    }
}

void ScriptListener::onReadyRead()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    if(!socket)
    {
        return;
    }
    const QByteArray raw = socket->property("buf").toByteArray() + socket->readAll();
    if(raw.size() > kMaxHeaderBytes + kMaxBodyBytes)
    {
        socket->setProperty("buf", QByteArray());
        socket->write(httpResponse(413, "Payload Too Large",
                                   "{\"ok\":false,\"error\":\"request too large\"}"));
        socket->disconnectFromHost();
        return;
    }
    const int hdr_end = raw.indexOf("\r\n\r\n");
    if(hdr_end < 0)
    {
        if(raw.size() > kMaxHeaderBytes)
        {
            socket->setProperty("buf", QByteArray());
            socket->write(httpResponse(431, "Request Header Fields Too Large",
                                       "{\"ok\":false,\"error\":\"headers too large\"}"));
            socket->disconnectFromHost();
            return;
        }
        socket->setProperty("buf", raw);
        return;
    }
    int content_length = 0;
    const QByteArray headers = raw.left(hdr_end);
    for(const QByteArray& line : headers.split('\n'))
    {
        const QByteArray t = line.trimmed();
        if(t.toLower().startsWith("content-length:"))
        {
            bool ok = false;
            content_length = t.mid(15).trimmed().toInt(&ok);
            if(!ok)
            {
                socket->setProperty("buf", QByteArray());
                socket->write(httpResponse(400, "Bad Request",
                                           "{\"ok\":false,\"error\":\"invalid content-length\"}"));
                socket->disconnectFromHost();
                return;
            }
        }
    }
    if(content_length < 0 || content_length > kMaxBodyBytes)
    {
        socket->setProperty("buf", QByteArray());
        socket->write(httpResponse(413, "Payload Too Large",
                                   "{\"ok\":false,\"error\":\"body too large\"}"));
        socket->disconnectFromHost();
        return;
    }
    const QByteArray body = raw.mid(hdr_end + 4);
    if(body.size() < content_length)
    {
        socket->setProperty("buf", raw);
        return;
    }
    socket->setProperty("buf", QByteArray());
    handleRequest(socket, raw.left(hdr_end + 4 + content_length));
}

QByteArray ScriptListener::httpResponse(int code, const char* status, const QByteArray& body, const char* content_type)
{
    QByteArray out;
    out += "HTTP/1.1 ";
    out += QByteArray::number(code);
    out += " ";
    out += status;
    out += "\r\nContent-Type: ";
    out += content_type;
    out += "\r\nContent-Length: ";
    out += QByteArray::number(body.size());
    out += "\r\nConnection: close\r\n\r\n";
    out += body;
    return out;
}

void ScriptListener::handleRequest(QTcpSocket* socket, const QByteArray& raw)
{
    const int line_end = raw.indexOf("\r\n");
    const QByteArray request_line = line_end > 0 ? raw.left(line_end) : raw;
    const QList<QByteArray> parts = request_line.split(' ');
    const QByteArray method = parts.value(0);
    const QByteArray path = parts.value(1);

    auto reply = [&](int code, const char* status, const QByteArray& body) {
        socket->write(httpResponse(code, status, body));
        socket->disconnectFromHost();
    };

    /* Only local tools (VLC, no Origin) and browser extensions may drive the lights: a
       request from an ordinary web page carries its http(s) Origin and is refused. */
    {
        const int hdr_end = raw.indexOf("\r\n\r\n");
        const QByteArray headers = (hdr_end >= 0 ? raw.left(hdr_end) : raw).toLower();
        const int o = headers.indexOf("\r\norigin:");
        if(o >= 0)
        {
            const int e = headers.indexOf("\r\n", o + 2);
            const QByteArray origin = headers.mid(o + 9, (e < 0 ? headers.size() : e) - (o + 9)).trimmed();
            const bool extension = origin.startsWith("chrome-extension://") || origin.startsWith("moz-extension://")
                                   || origin.startsWith("extension://") || origin.startsWith("safari-web-extension://");
            /* "null" too: sandboxed iframes, data: / file: pages and redirected posts send it. */
            if(!origin.isEmpty() && !extension)
            {
                reply(403, "Forbidden", "{\"ok\":false,\"error\":\"web pages may not use this API\"}");
                return;
            }
        }
        /* POSTs must say they are JSON: a web page cannot send that cross-origin without a CORS
           preflight (which this API never answers). VLC and the extension both send it. */
        if(raw.startsWith("POST") && !headers.contains("\r\ncontent-type: application/json")
           && !headers.contains("\r\ncontent-type:application/json"))
        {
            reply(415, "Unsupported Media Type", "{\"ok\":false,\"error\":\"Content-Type: application/json required\"}");
            return;
        }
        /* DNS rebinding: a page on evil.example:27180 resolving to 127.0.0.1 sends its own Host.
           Only requests addressed to this computer by name are answered. */
        const int h = headers.indexOf("\r\nhost:");
        if(h >= 0)
        {
            const int e = headers.indexOf("\r\n", h + 2);
            QByteArray host = headers.mid(h + 7, (e < 0 ? headers.size() : e) - (h + 7)).trimmed();
            const int colon = host.lastIndexOf(':');
            if(colon > 0 && !host.endsWith(']'))
            {
                host = host.left(colon);
            }
            if(host != "127.0.0.1" && host != "localhost" && host != "[::1]")
            {
                reply(403, "Forbidden", "{\"ok\":false,\"error\":\"unexpected host\"}");
                return;
            }
        }
    }

    const int hdr_end = raw.indexOf("\r\n\r\n");
    const QByteArray body = hdr_end >= 0 ? raw.mid(hdr_end + 4) : QByteArray();
    const Answer answer = route(method, path, body);
    reply(answer.code, statusText(answer.code), answer.body);
}

ScriptListener::Answer ScriptListener::route(const QByteArray& method, const QByteArray& path, const QByteArray& body)
{
    if(method == "GET" && path == "/v1/health")
    {
        return {200, "{\"ok\":true,\"service\":\"openrgb3d.movie_sync\"}"};
    }
    if(method == "GET" && path == "/v1/catalog")
    {
        const std::string json = catalog_json_ ? catalog_json_() : "{\"effects\":[]}";
        return {200, QByteArray::fromStdString(json)};
    }
    if(method == "POST" && path.startsWith("/v1/effect"))
    {
        try
        {
            const nlohmann::json j = nlohmann::json::parse(body.size() ? body.constData() : "{}");
            const std::string effect_id = j.value("effect_id", "");
            const std::string edge = j.value("edge", "pulse");
            bool active = true;
            if(j.contains("active"))
            {
                active = j["active"].get<bool>();
            }
            if(effect_id.empty())
            {
                return {400, "{\"ok\":false,\"error\":\"effect_id required\"}"};
            }
            if(on_effect_)
            {
                on_effect_(effect_id, edge, active);
            }
            // Handler reports failures via status UI; always ack receipt so VLC keeps polling.
            const nlohmann::json ok = {{"ok", true}, {"effect_id", effect_id}};
            return {200, QByteArray::fromStdString(ok.dump())};
        }
        catch(const nlohmann::json::exception& ex)
        {
            LOG_WARNING("[3DSpatial] Movie Sync: ignored a malformed effect request: %s", ex.what());
            return {400, "{\"ok\":false,\"error\":\"invalid json\"}"};
        }
        catch(...)
        {
            LOG_WARNING("[3DSpatial] Movie Sync: an effect request failed");
            return {500, "{\"ok\":false,\"error\":\"effect request failed\"}"};
        }
    }
    if(method == "POST" && path.startsWith("/v1/stream"))
    {
        if(on_stream_)
        {
            on_stream_(body.toStdString());
        }
        return {200, "{\"ok\":true}"};
    }
    return {404, "{\"ok\":false,\"error\":\"not found\"}"};
}

unsigned char* ScriptListener::HandleSdkRequest(const unsigned char* data, unsigned int* size)
{
    const unsigned int in_size = (data && size) ? *size : 0;
    Answer answer{503, "{\"ok\":false,\"error\":\"Movie Sync is not running (add Movie Sync to the effect stack and turn on Script API)\"}"};
    if(in_size > kMaxHeaderBytes + kMaxBodyBytes)
    {
        answer = {413, "{\"ok\":false,\"error\":\"request too large\"}"};
    }
    else
    {
        const QByteArray in(reinterpret_cast<const char*>(data), (int)in_size);
        const int nl = in.indexOf('\n');
        const QList<QByteArray> parts = (nl >= 0 ? in.left(nl) : in).trimmed().split(' ');
        const QByteArray method = parts.value(0);
        const QByteArray path = parts.value(1);
        const QByteArray body = nl >= 0 ? in.mid(nl + 1) : QByteArray();

        /* Run on the listener's thread like an HTTP request; if the listener goes away first,
           Qt drops the call and the broken promise reads as "not running". */
        std::shared_ptr<std::promise<MovieSync::ScriptListener::Answer>> promise = std::make_shared<std::promise<Answer>>();
        std::future<Answer> result = promise->get_future();
        bool posted = false;
        {
            std::lock_guard<std::mutex> lock(g_started_mutex);
            if(g_started)
            {
                ScriptListener* listener = g_started;
                posted = QMetaObject::invokeMethod(listener, [listener, promise, method, path, body]() {
                    promise->set_value(listener->route(method, path, body));
                }, Qt::QueuedConnection);
            }
        }
        if(posted)
        {
            if(result.wait_for(std::chrono::seconds(1)) == std::future_status::ready)
            {
                try
                {
                    answer = result.get();
                }
                catch(const std::future_error&)
                {
                    /* Broken promise: the listener stopped before answering; reply "not running". */
                }
            }
            else
            {
                answer = {504, "{\"ok\":false,\"error\":\"Movie Sync did not answer in time\"}"};
            }
        }
    }

    const std::uint32_t status = (std::uint32_t)answer.code;
    const unsigned int out_size = (unsigned int)(sizeof(status) + answer.body.size());
    unsigned char* reply = new unsigned char[out_size];
    std::memcpy(reply, &status, sizeof(status));
    if(!answer.body.isEmpty())
    {
        std::memcpy(reply + sizeof(status), answer.body.constData(), answer.body.size());
    }
    if(size)
    {
        *size = out_size;
    }
    return reply;
}

} // namespace MovieSync

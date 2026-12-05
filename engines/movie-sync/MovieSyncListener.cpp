// SPDX-License-Identifier: GPL-2.0-or-later

#include "MovieSyncListener.h"

#include "PluginLog.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <map>
#include <memory>
#include <set>

namespace MovieSync
{

static constexpr int kMaxHeaderBytes = 8 * 1024;
static constexpr int kMaxBodyBytes = 64 * 1024;

static const char* const kNotRunning =
    "{\"ok\":false,\"error\":\"Movie Sync is not running (add Movie Sync to the effect stack and turn on Script API)\"}";

/* One loopback server per port, shared by every Movie Sync effect listening on it. Both maps are
   used on the main thread only (SDK packets are handed over to it). */
struct SharedServer
{
    QTcpServer* server = nullptr;
    std::vector<ScriptListener*> listeners;
};
static std::map<quint16, SharedServer> g_servers;
static std::vector<ScriptListener*> g_started;

static bool IsStarted(const ScriptListener* listener)
{
    return std::find(g_started.begin(), g_started.end(), listener) != g_started.end();
}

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
    std::map<quint16, SharedServer>::iterator it = g_servers.find(port);
    if(it == g_servers.end())
    {
        QTcpServer* server = new QTcpServer();
        if(!server->listen(QHostAddress::LocalHost, port))
        {
            if(error)
            {
                *error = server->errorString();
            }
            delete server;
            return false;
        }
        const quint16 bound = server->serverPort();
        /* Sockets are the server's children: they go when the last listener on the port stops. */
        connect(server, &QTcpServer::newConnection, server, [server, bound]() {
            while(server->hasPendingConnections())
            {
                QTcpSocket* socket = server->nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, bound]() { readSocket(socket, bound); });
                connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
            }
        });
        it = g_servers.emplace(bound, SharedServer{server, {}}).first;
    }
    it->second.listeners.push_back(this);
    g_started.push_back(this);
    port_ = it->first;
    listening_ = true;
    return true;
}

void ScriptListener::Stop()
{
    if(!listening_)
    {
        return;
    }
    listening_ = false;
    g_started.erase(std::remove(g_started.begin(), g_started.end(), this), g_started.end());
    std::map<quint16, SharedServer>::iterator it = g_servers.find(port_);
    if(it == g_servers.end())
    {
        return;
    }
    std::vector<ScriptListener*>& listeners = it->second.listeners;
    listeners.erase(std::remove(listeners.begin(), listeners.end(), this), listeners.end());
    if(listeners.empty())
    {
        /* Later, not now: Stop() may run inside one of this server's socket handlers. */
        it->second.server->close();
        it->second.server->deleteLater();
        g_servers.erase(it);
    }
}

bool ScriptListener::isListening() const
{
    return listening_;
}

void ScriptListener::readSocket(QTcpSocket* socket, quint16 port)
{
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
    handleRequest(socket, port, raw.left(hdr_end + 4 + content_length));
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

void ScriptListener::handleRequest(QTcpSocket* socket, quint16 port, const QByteArray& raw)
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
    const std::map<quint16, SharedServer>::const_iterator shared = g_servers.find(port);
    const Answer answer = route(shared != g_servers.end() ? shared->second.listeners : std::vector<ScriptListener*>(),
                                method, path, body);
    reply(answer.code, statusText(answer.code), answer.body);
}

ScriptListener::Answer ScriptListener::route(const std::vector<ScriptListener*>& to, const QByteArray& method,
                                             const QByteArray& path, const QByteArray& body)
{
    /* A copy: a handler may stop an effect (and change the lists) while we go through them. */
    const std::vector<ScriptListener*> targets = to;
    if(targets.empty())
    {
        return {503, kNotRunning};
    }
    if(method == "GET" && path == "/v1/health")
    {
        return {200, "{\"ok\":true,\"service\":\"openrgb3d.movie_sync\"}"};
    }
    if(method == "GET" && path == "/v1/catalog")
    {
        /* Every running Movie Sync effect's looks, each id once. */
        nlohmann::json merged = {{"effects", nlohmann::json::array()}};
        std::set<std::string> ids;
        for(ScriptListener* listener : targets)
        {
            if(!IsStarted(listener) || !listener->catalog_json_)
            {
                continue;
            }
            const nlohmann::json j = nlohmann::json::parse(listener->catalog_json_(), nullptr, false);
            if(j.is_discarded() || !j.contains("effects") || !j["effects"].is_array())
            {
                continue;
            }
            for(const nlohmann::json& e : j["effects"])
            {
                if(e.is_object() && ids.insert(e.value("id", std::string())).second)
                {
                    merged["effects"].push_back(e);
                }
            }
        }
        return {200, QByteArray::fromStdString(merged.dump())};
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
            for(ScriptListener* listener : targets)
            {
                if(IsStarted(listener) && listener->on_effect_)
                {
                    listener->on_effect_(effect_id, edge, active);
                }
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
        const std::string report = body.toStdString();
        for(ScriptListener* listener : targets)
        {
            if(IsStarted(listener) && listener->on_stream_)
            {
                listener->on_stream_(report);
            }
        }
        return {200, "{\"ok\":true}"};
    }
    return {404, "{\"ok\":false,\"error\":\"not found\"}"};
}

unsigned char* ScriptListener::HandleSdkRequest(const unsigned char* data, unsigned int* size)
{
    const unsigned int in_size = (data && size) ? *size : 0;
    Answer answer{503, kNotRunning};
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

        /* Run on the main thread like an HTTP request, for every started Movie Sync effect. If
           the application goes away first, Qt drops the call and the broken promise reads as
           "not running". */
        std::shared_ptr<std::promise<Answer>> promise = std::make_shared<std::promise<Answer>>();
        std::future<Answer> result = promise->get_future();
        QCoreApplication* app = QCoreApplication::instance();
        const bool posted = app && QMetaObject::invokeMethod(app, [promise, method, path, body]() {
            promise->set_value(route(g_started, method, path, body));
        }, Qt::QueuedConnection);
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

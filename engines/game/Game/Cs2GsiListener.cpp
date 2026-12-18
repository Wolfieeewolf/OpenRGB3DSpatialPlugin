// SPDX-License-Identifier: GPL-2.0-or-later

#include "Cs2GsiListener.h"
#include "GameLightingBridge.h"
#include "GameLightingFormat.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtGlobal>

#include <chrono>
#include <cstring>
#include <vector>

namespace
{

constexpr int kMaxHeaderBytes = 8 * 1024;
constexpr int kMaxBodyBytes = 256 * 1024;
constexpr int kIdleMs = 20000;

QByteArray HttpResponse(int code, const char* status, const QByteArray& body, const char* content_type = "text/plain")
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

std::uint64_t NowMs()
{
    using namespace std::chrono;
    return (std::uint64_t)duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

void PackDeviceGrid1x1(std::vector<char>& out,
                       const char* source,
                       std::uint32_t sequence,
                       std::uint8_t r,
                       std::uint8_t g,
                       std::uint8_t b)
{
    GameLightingFormat::DeviceGridHeader hdr{};
    std::memcpy(hdr.magic, GameLightingFormat::kMagic, 4);
    hdr.sequence = sequence;
    hdr.timestamp_ms = NowMs();
    hdr.frame_type = static_cast<std::uint8_t>(GameLightingFormat::FrameType::DeviceGrid);
    std::memset(hdr.source, 0, sizeof(hdr.source));
    if(source)
    {
        const std::size_t n = std::strlen(source);
        std::memcpy(hdr.source, source, n < sizeof(hdr.source) ? n : sizeof(hdr.source) - 1);
    }
    hdr.device_id = static_cast<std::uint8_t>(GameLightingFormat::DeviceId::Keyboard);
    hdr.rows = 1;
    hdr.cols = 1;
    hdr.flags = GameLightingFormat::kDeviceGridFlagActive;

    out.resize(sizeof(hdr) + 3);
    std::memcpy(out.data(), &hdr, sizeof(hdr));
    out[sizeof(hdr) + 0] = static_cast<char>(r);
    out[sizeof(hdr) + 1] = static_cast<char>(g);
    out[sizeof(hdr) + 2] = static_cast<char>(b);
}

QStringList SteamLibraryRoots()
{
    QStringList roots;
#ifdef Q_OS_WIN
    for(const char* key : {"HKEY_CURRENT_USER\\Software\\Valve\\Steam",
                           "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Valve\\Steam"})
    {
        QSettings st(QString::fromLatin1(key), QSettings::NativeFormat);
        const QString p = st.value(QStringLiteral("SteamPath")).toString();
        if(!p.isEmpty())
            roots << QDir::fromNativeSeparators(p);
    }
#endif
    for(const QString& guess : {
            QStringLiteral("C:/Program Files (x86)/Steam"),
            QStringLiteral("C:/Program Files/Steam"),
            QStringLiteral("D:/Steam"),
            QStringLiteral("E:/Steam"),
            QStringLiteral("F:/Steam"),
        })
    {
        if(QDir(guess).exists())
            roots << guess;
    }
    roots.removeDuplicates();
    return roots;
}

QStringList SteamLibraryFolders(const QString& steam_root)
{
    QStringList libs;
    libs << QDir(steam_root).filePath(QStringLiteral("steamapps"));
    const QString vdf = QDir(steam_root).filePath(QStringLiteral("steamapps/libraryfolders.vdf"));
    QFile f(vdf);
    if(!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return libs;
    const QString text = QString::fromUtf8(f.readAll());
    QRegularExpression re(QStringLiteral("\"path\"\\s+\"([^\"]+)\""));
    QRegularExpressionMatchIterator it = re.globalMatch(text);
    while(it.hasNext())
    {
        QString path = it.next().captured(1);
        path.replace(QLatin1String("\\\\"), QLatin1String("\\"));
        path = QDir::fromNativeSeparators(path);
        libs << QDir(path).filePath(QStringLiteral("steamapps"));
    }
    libs.removeDuplicates();
    return libs;
}

} // namespace

Cs2GsiListener::Cs2GsiListener(QObject* parent)
    : QObject(parent)
{
    idle_timer_ = new QTimer(this);
    idle_timer_->setInterval(1000);
    connect(idle_timer_, &QTimer::timeout, this, &Cs2GsiListener::checkIdle);
}

Cs2GsiListener::~Cs2GsiListener()
{
    Stop();
}

bool Cs2GsiListener::Start(quint16 port, QString* error)
{
    Stop();
    server_ = new QTcpServer(this);
    if(!server_->listen(QHostAddress::LocalHost, port))
    {
        if(error)
            *error = server_->errorString();
        delete server_;
        server_ = nullptr;
        return false;
    }
    port_ = server_->serverPort();
    connect(server_, &QTcpServer::newConnection, this, &Cs2GsiListener::onNewConnection);
    listening_ = true;
    idle_timer_->start();
    emit statusChanged();
    return true;
}

void Cs2GsiListener::Stop()
{
    if(idle_timer_)
        idle_timer_->stop();
    if(session_open_)
        endSessionIfOurs();
    if(server_)
    {
        server_->close();
        server_->deleteLater();
        server_ = nullptr;
    }
    listening_ = false;
    emit statusChanged();
}

QString Cs2GsiListener::statusLine() const
{
    if(!listening_)
        return QStringLiteral("CS2 GSI: off");
    return QStringLiteral("CS2 GSI: listening :%1 — %2 (posts %3)")
        .arg(port_)
        .arg(last_event_)
        .arg(posts_);
}

void Cs2GsiListener::onNewConnection()
{
    if(!server_)
        return;
    while(server_->hasPendingConnections())
    {
        QTcpSocket* socket = server_->nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { readSocket(socket); });
        connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
    }
}

void Cs2GsiListener::readSocket(QTcpSocket* socket)
{
    const QByteArray raw = socket->property("buf").toByteArray() + socket->readAll();
    if(raw.size() > kMaxHeaderBytes + kMaxBodyBytes)
    {
        socket->setProperty("buf", QByteArray());
        socket->write(HttpResponse(413, "Payload Too Large", QByteArrayLiteral("too large")));
        socket->disconnectFromHost();
        return;
    }
    const int hdr_end = raw.indexOf("\r\n\r\n");
    if(hdr_end < 0)
    {
        if(raw.size() > kMaxHeaderBytes)
        {
            socket->setProperty("buf", QByteArray());
            socket->write(HttpResponse(431, "Request Header Fields Too Large", QByteArrayLiteral("headers")));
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
                socket->write(HttpResponse(400, "Bad Request", QByteArrayLiteral("bad length")));
                socket->disconnectFromHost();
                return;
            }
        }
    }
    if(content_length < 0 || content_length > kMaxBodyBytes)
    {
        socket->setProperty("buf", QByteArray());
        socket->write(HttpResponse(413, "Payload Too Large", QByteArrayLiteral("body")));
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
    handleHttp(socket, raw.left(hdr_end + 4 + content_length));
}

void Cs2GsiListener::handleHttp(QTcpSocket* socket, const QByteArray& raw)
{
    const int line_end = raw.indexOf("\r\n");
    const QByteArray request_line = line_end > 0 ? raw.left(line_end) : raw;
    const QList<QByteArray> parts = request_line.split(' ');
    const QByteArray method = parts.value(0);

    auto reply = [&](int code, const char* status, const QByteArray& body) {
        socket->write(HttpResponse(code, status, body));
        socket->disconnectFromHost();
    };

    /* DNS rebinding: only localhost Host. */
    {
        const int hdr_end = raw.indexOf("\r\n\r\n");
        const QByteArray headers = (hdr_end >= 0 ? raw.left(hdr_end) : raw).toLower();
        const int h = headers.indexOf("\r\nhost:");
        if(h >= 0)
        {
            const int e = headers.indexOf("\r\n", h + 2);
            QByteArray host = headers.mid(h + 7, (e < 0 ? headers.size() : e) - (h + 7)).trimmed();
            const int colon = host.lastIndexOf(':');
            if(colon > 0 && !host.endsWith(']'))
                host = host.left(colon);
            if(host != "127.0.0.1" && host != "localhost" && host != "[::1]")
            {
                reply(403, "Forbidden", QByteArrayLiteral("host"));
                return;
            }
        }
    }

    if(method == "GET")
    {
        const QByteArray body =
            QByteArrayLiteral("cs2_gsi ok posts=") + QByteArray::number((int)posts_) +
            QByteArrayLiteral(" event=") + last_event_.toUtf8() + QByteArrayLiteral("\n");
        reply(200, "OK", body);
        return;
    }

    if(method != "POST")
    {
        reply(405, "Method Not Allowed", QByteArrayLiteral("POST only"));
        return;
    }

    const int hdr_end = raw.indexOf("\r\n\r\n");
    const QByteArray body = hdr_end >= 0 ? raw.mid(hdr_end + 4) : QByteArray();
    int r = 0, g = 0, b = 0;
    QString event;
    colourFromGsi(body, r, g, b, event);
    last_post_ms_ = QDateTime::currentMSecsSinceEpoch();
    ++posts_;
    pushColour(r, g, b, event);
    reply(200, "OK", QByteArrayLiteral("ok"));
}

void Cs2GsiListener::colourFromGsi(const QByteArray& json, int& r, int& g, int& b, QString& event)
{
    r = g = b = 0;
    event = QStringLiteral("IDLE");
    const QJsonDocument doc = QJsonDocument::fromJson(json.isEmpty() ? QByteArrayLiteral("{}") : json);
    if(!doc.isObject())
        return;
    const QJsonObject root = doc.object();
    const QJsonObject player = root.value(QStringLiteral("player")).toObject();
    const QJsonObject state = player.value(QStringLiteral("state")).toObject();
    const QJsonObject round_ = root.value(QStringLiteral("round")).toObject();

    const int flashed = state.value(QStringLiteral("flashed")).toInt(0);
    if(flashed > 0)
    {
        const double t = qMin(qMax(flashed, 0), 255) / 255.0;
        const int v = (int)qRound(255.0 * t);
        r = g = b = v;
        event = QStringLiteral("FLASHED");
        return;
    }

    const int burning = state.value(QStringLiteral("burning")).toInt(0);
    if(burning > 0)
    {
        const double t = qMin(qMax(burning, 0), 255) / 255.0;
        r = (int)qRound(255.0 * t);
        g = (int)qRound(80.0 * t);
        b = 0;
        event = QStringLiteral("BURNING");
        return;
    }

    const int smoked = state.value(QStringLiteral("smoked")).toInt(0);
    if(smoked > 80)
    {
        const double t = qMin(smoked, 255) / 255.0;
        const int gv = (int)qRound(90.0 * t);
        r = g = gv;
        b = (int)qRound(110.0 * t);
        event = QStringLiteral("SMOKED");
        return;
    }

    const QJsonValue health_v = state.value(QStringLiteral("health"));
    if(!health_v.isUndefined() && health_v.toInt(100) <= 0)
    {
        r = 24;
        g = b = 0;
        event = QStringLiteral("DEAD");
        return;
    }

    const QString bomb = round_.value(QStringLiteral("bomb")).toString().toLower();
    if(bomb == QLatin1String("planted"))
    {
        const bool on = ((NowMs() / 500) & 1ull) == 0;
        if(on)
        {
            r = 255;
            g = 48;
            b = 0;
        }
        else
        {
            r = 40;
            g = 8;
            b = 0;
        }
        event = QStringLiteral("BOMB");
        return;
    }
    if(bomb == QLatin1String("exploded"))
    {
        r = 255;
        g = 220;
        b = 120;
        event = QStringLiteral("EXPLODED");
        return;
    }
    if(bomb == QLatin1String("defused"))
    {
        r = 40;
        g = 160;
        b = 255;
        event = QStringLiteral("DEFUSED");
        return;
    }

    const QString phase = round_.value(QStringLiteral("phase")).toString().toLower();
    if(phase == QLatin1String("freezetime"))
    {
        r = 28;
        g = 64;
        b = 150;
        event = QStringLiteral("FREEZE");
        return;
    }

    if(!health_v.isUndefined())
    {
        const double h = qBound(0, qMin(100, health_v.toInt(100)), 100) / 100.0;
        r = (int)qRound(255.0 * (1.0 - h));
        g = (int)qRound(210.0 * h);
        b = (int)qRound(24.0 * h);
        event = QStringLiteral("HEALTH");
    }
}

void Cs2GsiListener::pushColour(int r, int g, int b, const QString& event)
{
    last_event_ = event;
    if(session_open_ && r == last_r_ && g == last_g_ && b == last_b_)
    {
        emit statusChanged();
        return;
    }
    last_r_ = r;
    last_g_ = g;
    last_b_ = b;

    std::vector<char> frame;
    PackDeviceGrid1x1(frame, kSource, sequence_, (std::uint8_t)qBound(0, r, 255),
                      (std::uint8_t)qBound(0, g, 255), (std::uint8_t)qBound(0, b, 255));
    sequence_ = (sequence_ + 1u) & 0xffffffffu;
    if(GameLightingBridge::IngestFrame(frame.data(), frame.size()))
        session_open_ = true;
    emit statusChanged();
}

void Cs2GsiListener::endSessionIfOurs()
{
    GameLightingBridge::ClearSnapshot(kSource);
    session_open_ = false;
    last_r_ = last_g_ = last_b_ = -1;
    last_event_ = QStringLiteral("IDLE");
    emit statusChanged();
}

void Cs2GsiListener::checkIdle()
{
    if(!session_open_ || last_post_ms_ <= 0)
        return;
    if(QDateTime::currentMSecsSinceEpoch() - last_post_ms_ >= kIdleMs)
        endSessionIfOurs();
}

QString Cs2GsiListener::FindCs2CfgDir()
{
    for(const QString& root : SteamLibraryRoots())
    {
        for(const QString& lib : SteamLibraryFolders(root))
        {
            const QString cfg = QDir(lib).filePath(
                QStringLiteral("common/Counter-Strike Global Offensive/game/csgo/cfg"));
            if(QDir(cfg).exists())
                return QDir::cleanPath(cfg);
        }
    }
    return {};
}

QString Cs2GsiListener::CfgContents(quint16 port)
{
    return QStringLiteral(
               "\"OpenRGB GameSense\"\n"
               "{\n"
               "    \"uri\"           \"http://127.0.0.1:%1\"\n"
               "    \"timeout\"       \"1.1\"\n"
               "    \"buffer\"        \"0.0\"\n"
               "    \"throttle\"      \"0.1\"\n"
               "    \"heartbeat\"     \"10.0\"\n"
               "    \"data\"\n"
               "    {\n"
               "        \"provider\"            \"1\"\n"
               "        \"map\"                 \"1\"\n"
               "        \"round\"               \"1\"\n"
               "        \"player_id\"           \"1\"\n"
               "        \"player_state\"        \"1\"\n"
               "        \"player_weapons\"      \"1\"\n"
               "        \"player_match_stats\"  \"1\"\n"
               "    }\n"
               "}\n")
        .arg(port);
}

bool Cs2GsiListener::InstallCfg(const QString& cfg_dir, quint16 port, QString* error)
{
    if(cfg_dir.isEmpty() || !QDir(cfg_dir).exists())
    {
        if(error)
            *error = QStringLiteral("CS2 cfg folder not found");
        return false;
    }
    const QString dest = QDir(cfg_dir).filePath(QString::fromLatin1(kCfgFileName));
    QFile f(dest);
    if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    {
        if(error)
            *error = f.errorString();
        return false;
    }
    const QByteArray data = CfgContents(port).toUtf8();
    if(f.write(data) != data.size())
    {
        if(error)
            *error = QStringLiteral("Failed to write cfg");
        return false;
    }
    return true;
}

bool Cs2GsiListener::UninstallCfg(const QString& cfg_dir, QString* error)
{
    if(cfg_dir.isEmpty())
    {
        if(error)
            *error = QStringLiteral("CS2 cfg folder not found");
        return false;
    }
    const QString dest = QDir(cfg_dir).filePath(QString::fromLatin1(kCfgFileName));
    if(!QFile::exists(dest))
        return true;
    if(!QFile::remove(dest))
    {
        if(error)
            *error = QStringLiteral("Could not remove %1").arg(dest);
        return false;
    }
    return true;
}

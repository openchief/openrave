#include "MediaServer.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUrl>
#include <functional>

namespace {

constexpr qint64 Chunk = 256 * 1024;
constexpr int MaxRequest = 8 * 1024; // a request's headers; more is not a TV playing a file

QByteArray token()
{
    QByteArray bytes(16, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(bytes.data()), 4);
    return bytes.toHex();
}

void respond(QTcpSocket *s, const QByteArray &status)
{
    s->write("HTTP/1.1 " + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    s->disconnectFromHost();
}

} // namespace

MediaServer::MediaServer(QObject *parent) : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, &MediaServer::onConnection);
}

QString MediaServer::add(const QString &name, Shared shared, const QHostAddress &local)
{
    if (!m_server.isListening() && !m_server.listen(QHostAddress::AnyIPv4, 0))
        return {};
    const QString key = QStringLiteral("/%1/%2").arg(QString::fromLatin1(token()), QString::fromLatin1(QUrl::toPercentEncoding(name.left(120))));
    shared.allowed = QHostAddress(shared.allowed.toIPv4Address());
    m_shared.insert(key, shared);
    return QStringLiteral("http://%1:%2%3").arg(QHostAddress(local.toIPv4Address()).toString()).arg(m_server.serverPort()).arg(key);
}

QString MediaServer::share(const QString &path, const QString &contentType, const QHostAddress &allowed, const QHostAddress &local)
{
    return add(QFileInfo(path).fileName(), {path, contentType, allowed, {}, {}}, local);
}

QString MediaServer::shareStream(std::function<QIODevice *()> make, const QString &name, const QString &contentType,
                                 const QHostAddress &allowed, const QHostAddress &local)
{
    return add(name, {{}, contentType, allowed, std::move(make), {}}, local);
}

QString MediaServer::shareData(const QByteArray &data, const QString &name, const QString &contentType, const QHostAddress &allowed,
                               const QHostAddress &local)
{
    return add(name, {{}, contentType, allowed, {}, data}, local);
}

void MediaServer::clear()
{
    m_shared.clear();
    for (auto it = m_transfers.begin(); it != m_transfers.end(); ++it) {
        delete it.value().file;
        it.key()->abort();
    }
    m_transfers.clear();
}

void MediaServer::onConnection()
{
    while (QTcpSocket *s = m_server.nextPendingConnection()) {
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QObject::destroyed, this, [this, s] {
            if (auto t = m_transfers.take(s); t.file)
                delete t.file;
        });
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onRequest(s); });
        connect(s, &QTcpSocket::bytesWritten, this, [this, s] { pump(s); });
    }
}

void MediaServer::onRequest(QTcpSocket *s)
{
    if (m_transfers.contains(s))
        return; // one request per connection
    if (s->bytesAvailable() > MaxRequest) {
        s->abort();
        return;
    }
    const QByteArray head = s->peek(MaxRequest);
    if (!head.contains("\r\n\r\n"))
        return; // not all of it yet
    s->readAll();
    const QList<QByteArray> lines = head.left(head.indexOf("\r\n\r\n")).split('\n');
    const QList<QByteArray> request = lines.value(0).trimmed().split(' ');
    const QByteArray method = request.value(0), target = request.value(1);
    // Only what's shared, only with the address it was shared with.
    const auto it = m_shared.constFind(QString::fromUtf8(target));
    if (it == m_shared.constEnd() || QHostAddress(s->peerAddress().toIPv4Address()) != it->allowed) {
        respond(s, "404 Not Found");
        return;
    }
    if (method != "GET" && method != "HEAD") {
        respond(s, "405 Method Not Allowed");
        return;
    }
    if (it->make) { // a stream: made for this request, sent as it comes; it can't seek, so no ranges
        QIODevice *stream = it->make();
        stream->setParent(this);
        // DLNA TVs want to be told it's a stream they can't seek in (Cast ignores these).
        s->write("HTTP/1.1 200 OK\r\nContent-Type: " + it->contentType.toLatin1()
                 + "\r\nAccept-Ranges: none\r\ntransferMode.dlna.org: Streaming\r\n"
                   "contentFeatures.dlna.org: DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000\r\n"
                   "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n");
        if (method == "HEAD") {
            delete stream;
            s->disconnectFromHost();
            return;
        }
        connect(stream, &QIODevice::readyRead, s, [this, s] { pump(s); });
        m_transfers.insert(s, {stream, -1});
        pump(s);
        return;
    }
    QIODevice *file = it->data.isNull() ? static_cast<QIODevice *>(new QFile(it->path, this)) : new QBuffer(this);
    if (auto *b = qobject_cast<QBuffer *>(file))
        b->setData(it->data);
    if (!file->open(QIODevice::ReadOnly)) {
        delete file;
        respond(s, "404 Not Found");
        return;
    }
    const qint64 size = file->size();
    qint64 from = 0, to = size - 1;
    bool ranged = false;
    static const QRegularExpression range(QStringLiteral("^range:\\s*bytes=(\\d*)-(\\d*)\\s*$"), QRegularExpression::CaseInsensitiveOption);
    for (const QByteArray &line : lines) {
        const auto m = range.match(QString::fromLatin1(line.trimmed()));
        if (!m.hasMatch())
            continue;
        if (!m.captured(1).isEmpty()) { // bytes=a- or bytes=a-b
            from = m.captured(1).toLongLong();
            if (!m.captured(2).isEmpty())
                to = qMin(m.captured(2).toLongLong(), size - 1);
        } else if (!m.captured(2).isEmpty()) { // bytes=-n: the last n
            from = qMax<qint64>(0, size - m.captured(2).toLongLong());
        }
        ranged = true;
    }
    if (from > to || from >= size) {
        delete file;
        s->write("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" + QByteArray::number(size)
                 + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        s->disconnectFromHost();
        return;
    }
    QByteArray reply = ranged ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    reply += "Content-Type: " + it->contentType.toLatin1() + "\r\nAccept-Ranges: bytes\r\nContent-Length: "
             + QByteArray::number(to - from + 1) + "\r\n";
    if (ranged)
        reply += "Content-Range: bytes " + QByteArray::number(from) + '-' + QByteArray::number(to) + '/' + QByteArray::number(size) + "\r\n";
    // The Cast receiver is a web page (it asks with CORS); DLNA TVs want to be told they may seek by byte ranges.
    reply += "transferMode.dlna.org: Streaming\r\ncontentFeatures.dlna.org: DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000\r\n"
             "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n";
    s->write(reply);
    if (method == "HEAD") {
        delete file;
        s->disconnectFromHost();
        return;
    }
    file->seek(from);
    m_transfers.insert(s, {file, to - from + 1});
    pump(s);
}

void MediaServer::pump(QTcpSocket *s)
{
    auto it = m_transfers.find(s);
    if (it == m_transfers.end() || !it->file)
        return;
    // Keep about one chunk queued: a film goes out as the network takes it (a stream, as it's made).
    while (it->left != 0 && s->bytesToWrite() < Chunk) {
        const QByteArray data = it->file->read(it->left > 0 ? qMin(Chunk, it->left) : Chunk);
        if (data.isEmpty())
            break;
        if (it->left > 0)
            it->left -= data.size();
        s->write(data);
    }
    if (it->left == 0 || it->file->atEnd()) {
        delete it->file;
        m_transfers.erase(it);
        s->disconnectFromHost();
    }
}

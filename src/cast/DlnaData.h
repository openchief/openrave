#pragma once

#include "CastFormats.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QXmlStreamReader>
#include <optional>

// The pure parts of DLNA (UPnP AV) for casting (DlnaClient.h, CastDevices.h): SSDP answers, a renderer's description,
// SOAP envelopes and answers, DIDL-Lite metadata, times. Tested without a network (tests/cast_test.cpp). Everything a
// device sends is untrusted: sizes are capped, and its control links must point at the same machine it answered from.
namespace DlnaData {

constexpr int MaxDescription = 64 * 1024;
const QString AVTransport = QStringLiteral("urn:schemas-upnp-org:service:AVTransport:1");
const QString RenderingControl = QStringLiteral("urn:schemas-upnp-org:service:RenderingControl:1");
const QString ConnectionManager = QStringLiteral("urn:schemas-upnp-org:service:ConnectionManager:1");

// The question for renderers, multicast to 239.255.255.250:1900.
inline QByteArray search()
{
    return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
           "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
}

// An SSDP answer's headers, lower-cased names (LOCATION, USN, ST...). Empty if it isn't an HTTP 200 answer.
inline QHash<QString, QString> answer(const QByteArray &datagram)
{
    QHash<QString, QString> out;
    const QList<QByteArray> lines = datagram.left(4096).split('\n');
    if (lines.isEmpty() || !lines[0].startsWith("HTTP/1.1 200"))
        return out;
    for (const QByteArray &line : lines.mid(1)) {
        const int colon = line.indexOf(':');
        if (colon > 0)
            out.insert(QString::fromLatin1(line.left(colon)).trimmed().toLower(), QString::fromUtf8(line.mid(colon + 1)).trimmed().left(512));
    }
    return out;
}

struct Device {
    QString udn, name, model;
    QUrl avTransport, renderingControl, connectionManager; // control links, resolved
};

// A renderer's description (the XML at its LOCATION). Control links are resolved against base and kept only if they
// stay on base's host and port: a description can't send OpenRave anywhere else. nullopt without an AVTransport.
inline std::optional<Device> description(const QByteArray &xml, const QUrl &base)
{
    if (xml.size() > MaxDescription)
        return std::nullopt;
    Device d;
    QXmlStreamReader r(xml);
    QString serviceType, controlUrl, text;
    bool inService = false;
    int depth = 0, deviceDepth = 0;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            ++depth;
            const auto n = r.name();
            if (n == QLatin1String("device") && deviceDepth == 0)
                deviceDepth = depth;
            if (n == QLatin1String("service")) {
                inService = true;
                serviceType.clear();
                controlUrl.clear();
            }
            text.clear();
        } else if (r.isCharacters()) {
            text += r.text();
        } else if (r.isEndElement()) {
            const auto n = r.name();
            const QString t = text.trimmed().left(512);
            // The first (root) device's own fields, not those of devices nested in it.
            if (depth == deviceDepth + 1 && !inService) {
                if (n == QLatin1String("friendlyName")) d.name = t;
                else if (n == QLatin1String("modelName")) d.model = t;
                else if (n == QLatin1String("UDN")) d.udn = t;
            }
            if (inService && n == QLatin1String("serviceType")) serviceType = t;
            if (inService && n == QLatin1String("controlURL")) controlUrl = t;
            if (n == QLatin1String("service")) {
                inService = false;
                const QUrl url = base.resolved(QUrl(controlUrl));
                const bool same = url.scheme() == QLatin1String("http") && url.host() == base.host() && url.port(80) == base.port(80);
                if (same && serviceType.startsWith(AVTransport.chopped(1)) && d.avTransport.isEmpty()) d.avTransport = url;
                else if (same && serviceType.startsWith(RenderingControl.chopped(1)) && d.renderingControl.isEmpty()) d.renderingControl = url;
                else if (same && serviceType.startsWith(ConnectionManager.chopped(1)) && d.connectionManager.isEmpty()) d.connectionManager = url;
            }
            text.clear();
            --depth;
        }
    }
    if (r.hasError() || d.avTransport.isEmpty())
        return std::nullopt;
    return d;
}

inline QString escape(const QString &s)
{
    QString out = s;
    return out.replace(QLatin1Char('&'), QLatin1String("&amp;")).replace(QLatin1Char('<'), QLatin1String("&lt;"))
        .replace(QLatin1Char('>'), QLatin1String("&gt;")).replace(QLatin1Char('"'), QLatin1String("&quot;"));
}

// A SOAP request for one action of a service, its arguments in order (names and values; values are escaped here).
inline QByteArray soap(const QString &service, const QString &action, const QList<std::pair<QString, QString>> &args)
{
    QString body;
    for (const auto &[name, value] : args)
        body += QStringLiteral("<%1>%2</%1>").arg(name, escape(value));
    return QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                          "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%1 xmlns:u=\"%2\">%3</u:%1></s:Body></s:Envelope>")
        .arg(action, service, body).toUtf8();
}

// The text of each named element in a SOAP answer (e.g. RelTime, CurrentTransportState); a fault's errorDescription
// comes back under "fault".
inline QHash<QString, QString> fields(const QByteArray &xml)
{
    QHash<QString, QString> out;
    QXmlStreamReader r(xml.left(MaxDescription));
    QString name, text;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            name = r.name().toString();
            text.clear();
        } else if (r.isCharacters()) {
            text += r.text();
        } else if (r.isEndElement()) {
            const QString n = r.name().toString();
            if (n == name)
                out.insert(n == QLatin1String("errorDescription") || n == QLatin1String("faultstring") ? QStringLiteral("fault") : n, text.trimmed().left(1024));
            name.clear();
        }
    }
    return out;
}

// "1:02:03.5" or "0:00:07" as seconds; -1 for anything else (renderers say NOT_IMPLEMENTED too).
inline double seconds(const QString &time)
{
    const QStringList parts = time.split(QLatin1Char(':'));
    if (parts.size() != 3)
        return -1;
    bool a = false, b = false, c = false;
    const double h = parts[0].toDouble(&a), m = parts[1].toDouble(&b), s = parts[2].toDouble(&c);
    return a && b && c && h >= 0 && m >= 0 && s >= 0 ? h * 3600 + m * 60 + s : -1;
}

inline QString time(double s)
{
    const qint64 t = qint64(qMax(0.0, s));
    return QStringLiteral("%1:%2:%3").arg(t / 3600).arg(t / 60 % 60, 2, 10, QLatin1Char('0')).arg(t % 60, 2, 10, QLatin1Char('0'));
}

// The metadata a renderer gets with a link: title, and the resource with its type and, when known, length (a stream
// made as it goes can't tell it). live: no seeking (DLNA.ORG_OP=00).
inline QString didl(const QString &title, const QString &url, const QString &type, bool live, double duration = 0)
{
    const QString flags = live ? QStringLiteral("DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000")
                               : QStringLiteral("DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000");
    return QStringLiteral("<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
                          "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\"><item id=\"0\" parentID=\"-1\" restricted=\"1\">"
                          "<dc:title>%1</dc:title><upnp:class>object.item.videoItem</upnp:class>"
                          "<res protocolInfo=\"http-get:*:%2:%3\"%5>%4</res></item></DIDL-Lite>")
        .arg(escape(title.left(200)), escape(type), flags, escape(url),
             duration > 0 ? QStringLiteral(" duration=\"%1.000\"").arg(time(duration)) : QString());
}

// What a renderer plays, from its GetProtocolInfo sink list ("http-get:*:video/mp4:*,http-get:*:video/x-matroska:*,...").
// Containers come from the types it lists; codecs from the common DLNA profiles (H.264 with AAC, AC-3 or MP3).
inline CastFormats::Receiver receiver(const QString &sink)
{
    CastFormats::Receiver r;
    r.containers.clear();
    r.video = {"h264"};
    r.audio = {"aac", "mp3", "ac3"};
    for (const QString &entry : sink.split(QLatin1Char(','))) {
        const QString type = entry.section(QLatin1Char(':'), 2, 2).trimmed().toLower();
        if (type == QLatin1String("video/mp4"))
            r.containers << "mov" << "mp4" << "m4a" << "3gp" << "3g2" << "mj2";
        else if (type == QLatin1String("video/x-matroska") || type == QLatin1String("video/x-mkv"))
            r.containers << "matroska";
        else if (type == QLatin1String("video/webm"))
            r.containers << "webm";
        if (entry.contains(QLatin1String("HEVC"), Qt::CaseInsensitive) || type == QLatin1String("video/hevc"))
            r.video << "hevc";
    }
    if (r.containers.isEmpty())
        r.containers << "mov" << "mp4"; // says nothing useful: MP4, which every renderer takes
    r.video.removeDuplicates();
    return r;
}

} // namespace DlnaData

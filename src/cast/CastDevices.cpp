#include "CastDevices.h"
#include "DlnaData.h"
#include "Features.h"
#include "MdnsData.h"

#include <QNetworkReply>
#include <algorithm>
#include <limits>
#include <QNetworkDatagram>
#include <QNetworkInterface>

namespace {

const QString Service = QStringLiteral("_googlecast._tcp.local");
constexpr int AskEveryMs = 3000;
constexpr qint64 ForgetAfterMs = 12000; // four questions unanswered

// A name from the network, for a list: no control or direction characters, not too long.
QString clean(const QString &text)
{
    QString out;
    for (const QChar c : text)
        if (!c.isNonCharacter() && c.category() != QChar::Other_Control && c.category() != QChar::Other_Format)
            out += c;
    return out.simplified().left(80);
}

} // namespace

CastDevices::CastDevices(QObject *parent) : QObject(parent)
{
    m_clock.start();
    m_ask.setInterval(AskEveryMs);
    connect(&m_ask, &QTimer::timeout, this, &CastDevices::ask);
    connect(&m_socket, &QUdpSocket::readyRead, this, &CastDevices::read);
    connect(&m_ssdp, &QUdpSocket::readyRead, this, &CastDevices::readSsdp);
    // Hooks builds only (tests): OPENRAVE_CAST_DEVICE lists a TV without asking the network, for machines where
    // multicast doesn't get through (a test's pretend TV on 127.0.0.1). Never forgotten. <host>:<port>:<name> for a Cast
    // device; a DLNA renderer's description link (http://...) for one of those.
    const QStringList givens = BuildFeatures::Hooks ? qEnvironmentVariable("OPENRAVE_CAST_DEVICE").split(QLatin1Char(';'), Qt::SkipEmptyParts)
                                                    : QStringList();
    for (const QString &given : givens) {
      if (given.startsWith(QLatin1String("http://"))) {
        const QUrl location(given);
        describe(location, QHostAddress(location.host()));
      } else {
        const QStringList parts = given.split(QLatin1Char(':'));
        if (parts.size() >= 3 && !QHostAddress(parts[0]).isNull() && parts[1].toUInt() > 0) {
            const QString name = clean(parts.mid(2).join(QLatin1Char(':')));
            m_devices.insert(QStringLiteral("env:") + name, {QStringLiteral("env:") + name, name, QStringLiteral("Set by OPENRAVE_CAST_DEVICE"),
                                                             QHostAddress(parts[0]), quint16(parts[1].toUInt()), std::numeric_limits<qint64>::max()});
        }
      }
    }
}

void CastDevices::setSearching(bool on)
{
    if (on == searching())
        return;
    if (on) {
        if (m_socket.state() != QAbstractSocket::BoundState)
            m_socket.bind(QHostAddress::AnyIPv4, 0);
        if (m_ssdp.state() != QAbstractSocket::BoundState)
            m_ssdp.bind(QHostAddress::AnyIPv4, 0);
        m_ask.start();
        ask();
    } else {
        m_ask.stop();
    }
}

void CastDevices::ask()
{
    expire();
    const QByteArray q = MdnsData::query(Service);
    // On every interface that can reach a TV: Wi-Fi and Ethernet, not loopback.
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        const auto f = i.flags();
        if (!(f & QNetworkInterface::IsUp) || !(f & QNetworkInterface::IsRunning) || (f & QNetworkInterface::IsLoopBack)
            || !(f & QNetworkInterface::CanMulticast))
            continue;
        const QList<QNetworkAddressEntry> entries = i.addressEntries(); // one list: begin() and end() of the same
        const bool ipv4 = std::any_of(entries.begin(), entries.end(),
                                      [](const QNetworkAddressEntry &e) { return e.ip().protocol() == QAbstractSocket::IPv4Protocol; });
        if (!ipv4)
            continue;
        m_socket.setMulticastInterface(i);
        m_socket.writeDatagram(q, QHostAddress(QStringLiteral("224.0.0.251")), 5353);
        m_ssdp.setMulticastInterface(i);
        m_ssdp.writeDatagram(DlnaData::search(), QHostAddress(QStringLiteral("239.255.255.250")), 1900);
    }
}

void CastDevices::read()
{
    bool changedAny = false;
    while (m_socket.hasPendingDatagrams()) {
        const QNetworkDatagram d = m_socket.receiveDatagram(9000);
        const QHostAddress from(d.senderAddress().toIPv4Address()); // as IPv4, even if it came mapped
        if (from.isNull() || from.isLoopback())
            continue;
        // One device per answer: its instance, port (SRV) and details (TXT: id, fn = name, md = model).
        QString instance;
        quint16 port = 0;
        QHash<QString, QString> text;
        for (const MdnsData::Record &r : MdnsData::parse(d.data())) {
            if (r.type == MdnsData::TypePtr && r.name.compare(Service, Qt::CaseInsensitive) == 0)
                instance = r.target;
            else if (r.type == MdnsData::TypeSrv && r.name.endsWith(Service, Qt::CaseInsensitive))
                port = r.port;
            else if (r.type == MdnsData::TypeTxt && r.name.endsWith(Service, Qt::CaseInsensitive))
                text = r.text;
        }
        if (instance.isEmpty() && text.isEmpty())
            continue;
        const QString id = clean(text.value(QStringLiteral("id"), instance)).left(64);
        if (id.isEmpty())
            continue;
        Device &dev = m_devices[id];
        const Device before = dev;
        dev.id = id;
        dev.name = clean(text.value(QStringLiteral("fn"), instance.section(QLatin1Char('.'), 0, 0)));
        dev.model = clean(text.value(QStringLiteral("md")));
        dev.host = from;
        dev.port = port ? port : 8009;
        dev.seen = m_clock.elapsed();
        changedAny |= before.name != dev.name || before.host != dev.host || before.port != dev.port || before.model != dev.model;
    }
    if (changedAny)
        emit changed();
}

void CastDevices::readSsdp()
{
    while (m_ssdp.hasPendingDatagrams()) {
        const QNetworkDatagram d = m_ssdp.receiveDatagram(4096);
        const QHostAddress from(d.senderAddress().toIPv4Address());
        const QUrl location(DlnaData::answer(d.data()).value(QStringLiteral("location")));
        // Its description only from where it answered: a made-up LOCATION can't send OpenRave to another machine.
        if (from.isNull() || location.scheme() != QLatin1String("http") || QHostAddress(location.host()) != from)
            continue;
        bool known = false;
        for (Device &dev : m_devices)
            if (dev.location == location) {
                dev.seen = m_clock.elapsed();
                known = true;
            }
        if (!known)
            describe(location, from);
    }
}

void CastDevices::describe(const QUrl &location, const QHostAddress &from)
{
    if (m_describing.contains(location.toString()))
        return;
    m_describing.insert(location.toString());
    QNetworkRequest request(location);
    request.setTransferTimeout(4000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy); // no going elsewhere
    QNetworkReply *reply = m_net.get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got) {
        if (got > DlnaData::MaxDescription)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, location, from] {
        reply->deleteLater();
        m_describing.remove(location.toString());
        const auto d = reply->error() == QNetworkReply::NoError ? DlnaData::description(reply->read(DlnaData::MaxDescription + 1), location)
                                                                : std::nullopt;
        if (!d)
            return;
        Device dev;
        dev.id = QStringLiteral("dlna:") + clean(d->udn.isEmpty() ? location.toString() : d->udn).left(80);
        dev.name = clean(d->name.isEmpty() ? from.toString() : d->name);
        dev.model = clean(d->model);
        dev.host = from;
        dev.port = quint16(location.port(80));
        dev.seen = from.isLoopback() ? std::numeric_limits<qint64>::max() : m_clock.elapsed(); // a test's, given by address
        dev.kind = QStringLiteral("dlna");
        dev.avTransport = d->avTransport;
        dev.renderingControl = d->renderingControl;
        dev.connectionManager = d->connectionManager;
        dev.location = location;
        m_devices.insert(dev.id, dev);
        emit changed();
    });
}

void CastDevices::expire()
{
    const qint64 now = m_clock.elapsed();
    const auto n = m_devices.removeIf([now](const auto &it) { return it.value().seen != std::numeric_limits<qint64>::max() && now - it.value().seen > ForgetAfterMs; });
    if (n > 0)
        emit changed();
}

QVariantList CastDevices::devices() const
{
    QVariantList out;
    for (const Device &d : m_devices)
        out << QVariantMap{{"id", d.id}, {"name", d.name}, {"model", d.model}, {"host", d.host.toString()}, {"port", d.port},
                           {"kind", d.kind}, {"avTransport", d.avTransport}, {"renderingControl", d.renderingControl},
                           {"connectionManager", d.connectionManager}};
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("name").toString().localeAwareCompare(b.toMap().value("name").toString()) < 0;
    });
    return out;
}

QVariantMap CastDevices::find(const QString &id) const
{
    for (const QVariant &v : devices())
        if (v.toMap().value("id") == id)
            return v.toMap();
    return {};
}

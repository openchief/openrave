#include "CastDevices.h"
#include "Features.h"
#include "MdnsData.h"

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
    // Hooks builds only (tests): OPENRAVE_CAST_DEVICE=<host>:<port>:<name> lists a TV without asking the network, for
    // machines where multicast doesn't get through (a test's pretend TV on 127.0.0.1). Never forgotten.
    if (BuildFeatures::Hooks) {
        const QStringList parts = qEnvironmentVariable("OPENRAVE_CAST_DEVICE").split(QLatin1Char(':'));
        if (parts.size() >= 3 && !QHostAddress(parts[0]).isNull() && parts[1].toUInt() > 0) {
            const QString name = clean(parts.mid(2).join(QLatin1Char(':')));
            m_devices.insert(QStringLiteral("env:") + name, {QStringLiteral("env:") + name, name, QStringLiteral("Set by OPENRAVE_CAST_DEVICE"),
                                                             QHostAddress(parts[0]), quint16(parts[1].toUInt()), std::numeric_limits<qint64>::max()});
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
        out << QVariantMap{{"id", d.id}, {"name", d.name}, {"model", d.model}, {"host", d.host.toString()},
                           {"port", d.port}, {"kind", QStringLiteral("cast")}};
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

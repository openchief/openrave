#pragma once

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtEndian>

// mDNS (RFC 6762) for finding Cast devices (CastDevices.h): a one-question query, and the records of an answer. Pure,
// so it's tested without a network (tests/cast_test.cpp). Answers come from anyone on the network: every length and
// name pointer is checked, and names and texts are capped.
namespace MdnsData {

constexpr quint16 TypePtr = 12, TypeTxt = 16, TypeSrv = 33, TypeA = 1;
constexpr int MaxName = 255, MaxText = 255, MaxRecords = 64;

struct Record {
    QString name; // the owner, e.g. "Living-Room-1234._googlecast._tcp.local"
    quint16 type = 0;
    QString target; // PTR: the instance; SRV: the host
    quint16 port = 0; // SRV
    QHash<QString, QString> text; // TXT: key=value
    QHostAddress address; // A
};

// A query for PTR records of a service (e.g. "_googlecast._tcp.local"), asking for a unicast answer: we send from a
// port of our own, so the system's mDNS service keeps 5353, and devices answer us directly.
inline QByteArray query(const QString &service)
{
    QByteArray out(12, '\0');
    out[5] = 1; // one question
    for (const QString &label : service.split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
        const QByteArray l = label.toUtf8().left(63);
        out.append(char(l.size())).append(l);
    }
    out.append('\0');
    out.append(char(0)).append(char(TypePtr)); // QTYPE PTR
    out.append(char(0x80)).append(char(1)); // QCLASS IN, with the unicast-response bit
    return out;
}

// A name at offset pos, following compression pointers (each must point backwards, so no loops). Advances pos past it.
inline bool readName(const QByteArray &m, int &pos, QString &name)
{
    QStringList labels;
    int at = pos, jumps = 0, length = 0;
    bool jumped = false;
    while (true) {
        if (at >= m.size())
            return false;
        const quint8 len = quint8(m[at]);
        if (len == 0) {
            if (!jumped)
                pos = at + 1;
            break;
        }
        if ((len & 0xC0) == 0xC0) {
            if (at + 1 >= m.size() || ++jumps > 16)
                return false;
            const int to = ((len & 0x3F) << 8) | quint8(m[at + 1]);
            if (to >= at)
                return false; // only backwards
            if (!jumped)
                pos = at + 2;
            jumped = true;
            at = to;
            continue;
        }
        if (len > 63 || at + 1 + len > m.size() || (length += len + 1) > MaxName)
            return false;
        labels << QString::fromUtf8(m.constData() + at + 1, len);
        at += 1 + len;
    }
    name = labels.join(QLatin1Char('.'));
    return true;
}

// The records of an answer: answers, authority and additional sections alike. Empty if it doesn't parse.
inline QList<Record> parse(const QByteArray &m)
{
    QList<Record> out;
    if (m.size() < 12)
        return out;
    const auto u16 = [&m](int at) { return qFromBigEndian<quint16>(m.constData() + at); };
    const int questions = u16(4), records = u16(6) + u16(8) + u16(10);
    int pos = 12;
    for (int i = 0; i < questions; ++i) {
        QString skip;
        if (!readName(m, pos, skip) || (pos += 4) > m.size())
            return {};
    }
    for (int i = 0; i < records && i < MaxRecords; ++i) {
        Record r;
        if (!readName(m, pos, r.name) || pos + 10 > m.size())
            return out;
        r.type = u16(pos);
        const int len = u16(pos + 8);
        pos += 10;
        const int end = pos + len;
        if (end > m.size())
            return out;
        if (r.type == TypePtr) {
            int at = pos;
            if (!readName(m, at, r.target))
                return out;
        } else if (r.type == TypeSrv && len >= 7) {
            r.port = u16(pos + 4);
            int at = pos + 6;
            if (!readName(m, at, r.target))
                return out;
        } else if (r.type == TypeTxt) {
            for (int at = pos; at < end;) {
                const int n = quint8(m[at]);
                if (at + 1 + n > end)
                    break;
                const QString entry = QString::fromUtf8(m.constData() + at + 1, n).left(MaxText);
                if (const int eq = entry.indexOf(QLatin1Char('=')); eq > 0)
                    r.text.insert(entry.left(eq).toLower(), entry.mid(eq + 1));
                at += 1 + n;
            }
        } else if (r.type == TypeA && len == 4) {
            r.address = QHostAddress(qFromBigEndian<quint32>(m.constData() + pos));
        }
        out << r;
        pos = end;
    }
    return out;
}

} // namespace MdnsData

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtEndian>
#include <optional>

// The Cast protocol's one message (CastMessage, a protobuf) and its framing: a 4-byte big-endian length, then the
// message. Encoded and decoded by hand: six fields aren't worth a protobuf library. Pure, so it's tested without a TV
// (tests/cast_test.cpp). What comes from the TV is untrusted: lengths are checked and frames capped.
namespace CastV2Data {

constexpr int MaxFrame = 64 * 1024; // a status is a few KB; anything bigger is dropped with the connection

struct Message {
    QString source, destination, ns; // ns: e.g. "urn:x-cast:com.google.cast.media"
    QByteArray payload; // UTF-8 JSON
};

inline void varint(QByteArray &out, quint64 v)
{
    do {
        quint8 b = v & 0x7F;
        v >>= 7;
        out.append(char(v ? b | 0x80 : b));
    } while (v);
}
inline void field(QByteArray &out, int number, const QByteArray &bytes) // a length-delimited field
{
    varint(out, quint64(number) << 3 | 2);
    varint(out, quint64(bytes.size()));
    out.append(bytes);
}

// A frame to send: protocol_version 0 (CASTV2_1_0), the ids, the namespace, payload_type 0 (STRING), the payload.
inline QByteArray frame(const Message &m)
{
    QByteArray body;
    varint(body, 1 << 3 | 0); // field 1, varint
    varint(body, 0);
    field(body, 2, m.source.toUtf8());
    field(body, 3, m.destination.toUtf8());
    field(body, 4, m.ns.toUtf8());
    varint(body, 5 << 3 | 0);
    varint(body, 0);
    field(body, 6, m.payload);
    QByteArray out(4, '\0');
    qToBigEndian<quint32>(quint32(body.size()), out.data());
    return out + body;
}

inline bool readVarint(const QByteArray &b, int &pos, quint64 &v)
{
    v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (pos >= b.size())
            return false;
        const quint8 c = quint8(b[pos++]);
        v |= quint64(c & 0x7F) << shift;
        if (!(c & 0x80))
            return true;
    }
    return false;
}

// One message out of a frame body (without its length). Unknown fields are skipped; a binary payload is ignored.
inline std::optional<Message> decode(const QByteArray &b)
{
    Message m;
    int pos = 0;
    while (pos < b.size()) {
        quint64 key = 0, v = 0;
        if (!readVarint(b, pos, key))
            return {};
        const int number = int(key >> 3), wire = int(key & 7);
        if (wire == 0) {
            if (!readVarint(b, pos, v))
                return {};
        } else if (wire == 2) {
            if (!readVarint(b, pos, v) || v > quint64(b.size() - pos))
                return {};
            const QByteArray bytes = b.mid(pos, int(v));
            pos += int(v);
            if (number == 2) m.source = QString::fromUtf8(bytes);
            else if (number == 3) m.destination = QString::fromUtf8(bytes);
            else if (number == 4) m.ns = QString::fromUtf8(bytes);
            else if (number == 6) m.payload = bytes;
        } else {
            return {}; // CastMessage has no other wire types
        }
    }
    return m;
}

// Whole frames out of what's arrived; what's left of a partial one stays in buffer. false: a frame too big (drop the
// connection).
inline bool take(QByteArray &buffer, QList<Message> &out)
{
    while (buffer.size() >= 4) {
        const quint32 len = qFromBigEndian<quint32>(buffer.constData());
        if (len > quint32(MaxFrame))
            return false;
        if (buffer.size() < int(4 + len))
            break;
        if (const auto m = decode(buffer.mid(4, int(len))))
            out << *m;
        buffer.remove(0, int(4 + len));
    }
    return true;
}

} // namespace CastV2Data

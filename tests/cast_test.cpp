// The pure parts of casting: mDNS questions and answers (MdnsData.h), and the Cast protocol's framing (CastV2Data.h).
// Both read what anyone on the network sends, so the malformed cases matter as much as the good ones.
#include "CastV2Data.h"
#include "MdnsData.h"

#include <cstdio>

static int failures = 0;
static void expect(bool ok, const char *what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

// A DNS name, uncompressed.
static QByteArray name(const QString &n)
{
    QByteArray out;
    for (const QString &l : n.split('.')) {
        out.append(char(l.size()));
        out.append(l.toUtf8());
    }
    return out.append('\0');
}
static QByteArray u16(int v) { return QByteArray(1, char(v >> 8)) + char(v & 0xFF); }
static QByteArray record(const QByteArray &owner, int type, const QByteArray &data)
{
    return owner + u16(type) + u16(1) + QByteArray(4, '\0') + u16(int(data.size())) + data;
}

int main()
{
    using namespace MdnsData;
    const QByteArray q = query("_googlecast._tcp.local");
    expect(q.size() == 12 + 24 + 4 && q[5] == 1 && q.endsWith(QByteArray("\x00\x0c\x80\x01", 4)), "a PTR question asking for a unicast answer");

    // An answer as a TV sends it: PTR → instance, SRV with its port, TXT with id/fn/md, and its A record.
    const QString instance = "Living-Room-1234._googlecast._tcp.local";
    QByteArray txt;
    for (const QByteArray &e : {QByteArray("id=abc123"), QByteArray("fn=Living Room"), QByteArray("md=Chromecast")})
        txt.append(char(e.size())).append(e);
    QByteArray answer = QByteArray(4, '\0') + u16(0) + u16(4) + u16(0) + u16(0);
    answer += record(name("_googlecast._tcp.local"), TypePtr, name(instance));
    answer += record(name(instance), TypeSrv, u16(0) + u16(0) + u16(8009) + name("abc.local"));
    answer += record(name(instance), TypeTxt, txt);
    answer += record(name("abc.local"), TypeA, QByteArray("\xc0\xa8\x01\x14", 4));
    const QList<Record> rs = parse(answer);
    expect(rs.size() == 4, "four records");
    expect(rs.value(0).type == TypePtr && rs.value(0).target == instance, "PTR names the instance");
    expect(rs.value(1).port == 8009 && rs.value(1).target == "abc.local", "SRV gives port and host");
    expect(rs.value(2).text.value("fn") == "Living Room" && rs.value(2).text.value("md") == "Chromecast", "TXT keys");
    expect(rs.value(3).address == QHostAddress("192.168.1.20"), "A gives the address");

    // Compression: a pointer back to an earlier name.
    QByteArray compressed = QByteArray(4, '\0') + u16(0) + u16(1) + u16(0) + u16(0);
    const int at = compressed.size();
    compressed += name("_googlecast._tcp.local") + u16(TypePtr) + u16(1) + QByteArray(4, '\0');
    const QByteArray data = QByteArray("\x04") + "Hall" + char(0xC0) + char(at);
    compressed += u16(int(data.size())) + data;
    expect(parse(compressed).value(0).target == "Hall._googlecast._tcp.local", "a compressed name is followed");

    // Hostile answers: a pointer to itself, one pointing forwards, lengths past the end, a short header.
    QByteArray loop = QByteArray(4, '\0') + u16(0) + u16(1) + u16(0) + u16(0);
    loop += QByteArray(1, char(0xC0)) + char(loop.size());
    expect(parse(loop).isEmpty(), "a name pointing at itself is refused");
    QByteArray forward = QByteArray(4, '\0') + u16(0) + u16(1) + u16(0) + u16(0) + QByteArray(1, char(0xC0)) + char(40) + QByteArray(40, 'x');
    expect(parse(forward).isEmpty(), "a name pointing forwards is refused");
    QByteArray overrun = QByteArray(4, '\0') + u16(0) + u16(1) + u16(0) + u16(0) + name("a.local") + u16(TypeTxt) + u16(1) + QByteArray(4, '\0') + u16(500);
    expect(parse(overrun).isEmpty(), "data longer than the packet is refused");
    expect(parse(QByteArray(5, '\0')).isEmpty(), "a short packet is nothing");
    QString n;
    int pos = 0;
    expect(!readName(QByteArray(1, char(63)) + QByteArray(10, 'a'), pos, n), "a label past the end is refused");

    // The Cast protocol: a frame decodes back to what was sent.
    using namespace CastV2Data;
    const Message m{"sender-0", "receiver-0", "urn:x-cast:com.google.cast.receiver", R"({"type":"GET_STATUS","requestId":1})"};
    QByteArray buffer = frame(m);
    QList<Message> got;
    expect(take(buffer, got) && got.size() == 1 && buffer.isEmpty(), "one whole frame");
    expect(got.value(0).source == m.source && got.value(0).destination == m.destination && got.value(0).ns == m.ns
           && got.value(0).payload == m.payload, "fields come back as sent");
    // Arriving in pieces: nothing until it's whole, then it is.
    const QByteArray two = frame(m) + frame(m);
    QByteArray part = two.left(7);
    got.clear();
    expect(take(part, got) && got.isEmpty() && part.size() == 7, "a partial frame waits");
    part += two.mid(7);
    expect(take(part, got) && got.size() == 2 && part.isEmpty(), "then both frames come out");
    // A long payload (over 127 bytes: a multi-byte length).
    const Message big{"a", "b", "c", QByteArray(5000, 'x')};
    buffer = frame(big);
    got.clear();
    expect(take(buffer, got) && got.value(0).payload.size() == 5000, "a long payload");
    // Hostile: a frame claiming to be huge drops the connection; a broken body is skipped.
    QByteArray huge("\x7f\xff\xff\xff", 4);
    got.clear();
    expect(!take(huge, got), "a huge frame is refused");
    QByteArray broken = QByteArray("\x00\x00\x00\x03", 4) + QByteArray("\x12\x10\x41", 3); // a length past the end
    got.clear();
    expect(take(broken, got) && got.isEmpty() && broken.isEmpty(), "a broken message is skipped, the stream goes on");

    if (failures == 0)
        std::printf("cast: all passed\n");
    return failures == 0 ? 0 : 1;
}

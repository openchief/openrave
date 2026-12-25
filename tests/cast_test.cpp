// The pure parts of casting: mDNS questions and answers (MdnsData.h), the Cast protocol's framing (CastV2Data.h), and
// what to do with a file a TV can't play (CastFormats.h).
// Both read what anyone on the network sends, so the malformed cases matter as much as the good ones.
#include "CastFormats.h"
#include "CastV2Data.h"
#include "DlnaData.h"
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

    // What to do with a file (CastFormats): straight, repackaged or converted.
    using namespace CastFormats;
    const auto stream = [](int index, const char *codec, const char *pix = "", bool def = false) {
        Stream s;
        s.index = index;
        s.codec = codec;
        s.pixelFormat = pix;
        s.isDefault = def;
        return s;
    };
    Probe mp4;
    mp4.container = "mov,mp4,m4a,3gp,3g2,mj2";
    mp4.video = stream(0, "h264", "yuv420p");
    mp4.audio = {stream(1, "aac")};
    expect(plan(mp4, -1).mode == Plan::Direct, "MP4 with H.264 and AAC goes as it is");
    Probe mkv = mp4;
    mkv.container = "matroska,webm";
    expect(plan(mkv, -1).mode == Plan::Repackage, "MKV with the same codecs is repackaged");
    Receiver newer;
    newer.containers << "matroska";
    expect(plan(mkv, -1, newer).mode == Plan::Direct, "a receiver that takes MKV gets it as it is");
    Probe webm = mkv;
    webm.video = stream(0, "vp9");
    webm.audio = {stream(1, "opus")};
    expect(plan(webm, -1).mode == Plan::Direct, "WebM (Matroska with VP9 and Opus) goes as it is");
    Probe dts = mkv;
    dts.audio = {stream(1, "dts")};
    const Plan pd = plan(dts, -1);
    expect(pd.mode == Plan::Convert && pd.convertAudio && !pd.convertVideo && pd.why == "sound", "DTS sound is converted, the video copied");
    Probe hevc = mp4;
    hevc.video = stream(0, "hevc", "yuv420p10le");
    const Plan ph = plan(hevc, -1);
    expect(ph.mode == Plan::Convert && ph.convertVideo && !ph.convertAudio && ph.why == "video", "HEVC video is converted");
    Probe tenbit = mp4;
    tenbit.video = stream(0, "h264", "yuv420p10le");
    expect(plan(tenbit, -1).convertVideo, "10-bit H.264 is converted (TVs don't decode it)");
    Probe both = hevc;
    both.audio = {stream(1, "ac3")};
    expect(plan(both, -1).why == "video and sound", "both said");
    Probe tracks = mp4;
    tracks.audio = {stream(1, "aac", "", true), stream(2, "aac")};
    const Plan pt = plan(tracks, 2);
    expect(pt.mode == Plan::Repackage && pt.audio == 2, "a second audio track picked: repackaged with just that one");
    expect(plan(tracks, -1).audio == 1, "nothing picked: the default track");
    expect(plan(tracks, 9).audio == 1, "a track the file doesn't have: the default");
    Probe silent = mp4;
    silent.audio.clear();
    expect(plan(silent, -1).mode == Plan::Direct && plan(silent, -1).audio == -1, "no sound at all is fine");
    expect(convertedSize(3840, 2160, 1080) == std::make_pair(1920, 1080), "4K comes down to 1080p");
    expect(convertedSize(1280, 720, 1080) == std::make_pair(1280, 720), "720p stays");
    expect(convertedSize(1919, 803, 1080) == std::make_pair(1918, 802), "even sides");
    expect(videoBitrate(1920, 1080) > 7000000 && videoBitrate(1920, 1080) < 9000000 && videoBitrate(320, 240) == 1500000, "bitrates");

    // DLNA (DlnaData): answers, descriptions, SOAP, times, metadata, what a renderer plays.
    const auto ans = DlnaData::answer("HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.50:9197/dmr\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n");
    expect(ans.value("location") == "http://192.168.1.50:9197/dmr" && ans.value("st").contains("MediaRenderer"), "an SSDP answer's headers");
    expect(DlnaData::answer("M-SEARCH * HTTP/1.1\r\nST: x\r\n\r\n").isEmpty(), "a question isn't an answer");
    const QByteArray desc = R"(<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><device>
        <friendlyName>Living Room &amp; TV</friendlyName><modelName>Model X</modelName><UDN>uuid:1234</UDN><serviceList>
        <service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>/upnp/control/AVTransport1</controlURL></service>
        <service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><controlURL>http://192.168.1.50:9197/rc</controlURL></service>
        <service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><controlURL>http://10.0.0.9/elsewhere</controlURL></service>
        </serviceList><deviceList><device><friendlyName>Nested</friendlyName></device></deviceList></device></root>)";
    const auto dev = DlnaData::description(desc, QUrl("http://192.168.1.50:9197/dmr"));
    expect(dev && dev->name == "Living Room & TV" && dev->model == "Model X" && dev->udn == "uuid:1234", "a description's name, model and id");
    expect(dev && dev->avTransport == QUrl("http://192.168.1.50:9197/upnp/control/AVTransport1") && dev->renderingControl == QUrl("http://192.168.1.50:9197/rc"),
           "control links resolved against the description's address");
    expect(dev && dev->connectionManager.isEmpty(), "a control link to another machine is dropped");
    expect(!DlnaData::description("<root><device><friendlyName>No transport</friendlyName></device></root>", QUrl("http://1.2.3.4/")),
           "no AVTransport: not a renderer");
    expect(!DlnaData::description(QByteArray(70000, 'x'), QUrl("http://1.2.3.4/")), "an oversized description is refused");
    const QByteArray env = DlnaData::soap(DlnaData::AVTransport, "SetAVTransportURI", {{"InstanceID", "0"}, {"CurrentURI", "http://a/b?x=1&y=<2>"}});
    expect(env.contains("<u:SetAVTransportURI xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">") && env.contains("x=1&amp;y=&lt;2&gt;"),
           "a SOAP request, its values escaped");
    const auto f = DlnaData::fields(R"(<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:GetPositionInfoResponse xmlns:u="urn:schemas-upnp-org:service:AVTransport:1"><RelTime>0:01:23</RelTime><TrackDuration>1:30:00.500</TrackDuration></u:GetPositionInfoResponse></s:Body></s:Envelope>)");
    expect(DlnaData::seconds(f.value("RelTime")) == 83 && DlnaData::seconds(f.value("TrackDuration")) == 5400.5, "a position answer, as seconds");
    expect(DlnaData::fields(R"(<s:Fault xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><detail><UPnPError xmlns="urn:schemas-upnp-org:control-1-0"><errorDescription>Illegal MIME</errorDescription></UPnPError></detail></s:Fault>)").value("fault") == "Illegal MIME",
           "a fault's description");
    expect(DlnaData::seconds("NOT_IMPLEMENTED") == -1 && DlnaData::seconds("1:2") == -1, "a time that isn't one");
    expect(DlnaData::time(3725.9) == "1:02:05", "seconds as a seek target");
    const QString meta = DlnaData::didl("Heat & <More>", "http://h/f.mp4?a=1&b=2", "video/mp4", false);
    expect(meta.contains("<dc:title>Heat &amp; &lt;More&gt;</dc:title>") && meta.contains("a=1&amp;b=2") && meta.contains("DLNA.ORG_OP=01"),
           "metadata escaped, seekable");
    expect(DlnaData::didl("x", "u", "video/mp4", true).contains("DLNA.ORG_OP=00"), "a live stream isn't seekable");
    const Receiver mp4Only = DlnaData::receiver("http-get:*:video/mp4:*,http-get:*:audio/mpeg:*");
    expect(mp4Only.containers.contains("mp4") && !mp4Only.containers.contains("matroska") && mp4Only.audio.contains("ac3"), "an MP4 renderer");
    expect(plan(mkv, -1, mp4Only).mode == Plan::Repackage, "MKV is repackaged for it");
    const Receiver withMkv = DlnaData::receiver("http-get:*:video/mp4:*,http-get:*:video/x-matroska:*");
    expect(plan(mkv, -1, withMkv).mode == Plan::Direct, "a renderer that lists MKV gets it as it is");
    Probe ac3mkv = mkv;
    ac3mkv.audio = {stream(1, "ac3")};
    expect(plan(ac3mkv, -1, withMkv).mode == Plan::Direct, "AC-3, which DLNA TVs play, isn't converted for one");
    expect(DlnaData::receiver("").containers.contains("mp4"), "a renderer that says nothing: MP4");

    if (failures == 0)
        std::printf("cast: all passed\n");
    return failures == 0 ? 0 : 1;
}

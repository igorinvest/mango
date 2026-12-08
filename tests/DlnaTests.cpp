// DLNA: SSDP messages, URLs in device descriptions, reading a renderer's
// description, the joined MPEG-TS stream (Progressive), and control
// against a fake renderer on 127.0.0.1.

#include <httplib.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <pugixml.hpp>
#include <string>
#include <thread>
#include <vector>

#include "TestCheck.hpp"
#include "dlna/DlnaDidl.hpp"
#include "dlna/DlnaProtocol.hpp"
#include "dlna/DlnaSoap.hpp"
#include "dlna/DlnaUrl.hpp"
#include "dlna/SsdpMessage.hpp"
#include "dlna/control/DlnaControl.hpp"
#include "dlna/control/DlnaDescription.hpp"
#include "dlna/control/DlnaDeviceName.hpp"
#include "dlna/server/DlnaConnectionManager.hpp"
#include "dlna/server/DlnaContentDirectory.hpp"
#include "dlna/server/DlnaLibraryTree.hpp"
#include "dlna/server/DlnaServerDescription.hpp"
#include "dlna/server/DlnaServerIdentity.hpp"
#include "dlna/server/ProgressiveStream.hpp"
#include "dlna/server/SsdpAdvertiser.hpp"
#include "file/DecimalText.hpp"
#include "pipeline/stream/profiles/PlaylistType.hpp"
#include "server/HlsSegmentList.hpp"

namespace
{

using mango::DlnaDescription;
using mango::DlnaUrl;
using mango::SsdpMessage;

void SearchReplyParses()
{
    const auto reply = SsdpMessage::Parse(
        "HTTP/1.1 200 OK\r\n"
        "CACHE-CONTROL: max-age=1800\r\n"
        "Location:  http://192.168.1.20:9197/dmr \r\n"
        "st: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
        "USN: uuid:abc::urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
        "\r\n");
    Check(reply.has_value(), "reply parses");
    Check(reply->IsSearchReply(), "200 is a search reply");
    Check(reply->Header("location") == "http://192.168.1.20:9197/dmr", "header names any case, value trimmed");
    Check(reply->Header("st") == "urn:schemas-upnp-org:device:MediaRenderer:1", "lowercase header name");
    Check(reply->Header("server").empty(), "missing header is empty");
}

void NotifyIsNotAReply()
{
    const auto notify = SsdpMessage::Parse("NOTIFY * HTTP/1.1\nNT: upnp:rootdevice\n\n");
    Check(notify.has_value() && !notify->IsSearchReply(), "NOTIFY isn't a search reply");
    Check(notify->Header("nt") == "upnp:rootdevice", "bare \\n line ends");
    Check(!SsdpMessage::Parse("").has_value(), "empty text doesn't parse");
}

// The TV's own address leaves its name, with the brackets or separator.
void DeviceNameWithoutAddress()
{
    const std::string ip = "192.168.0.14";
    Check(mango::DlnaDeviceName("TCL TV (192.168.0.14)", ip) == "TCL TV", "in brackets");
    Check(mango::DlnaDeviceName("[TV] 192.168.0.14", ip) == "[TV]", "after a prefix");
    Check(mango::DlnaDeviceName("Living Room - 192.168.0.14", ip) == "Living Room", "after a separator");
    Check(mango::DlnaDeviceName("192.168.0.14: Bedroom", ip) == "Bedroom", "before the name");
    Check(mango::DlnaDeviceName("Living Room", ip) == "Living Room", "a name without it stays");
    Check(mango::DlnaDeviceName("192.168.0.14", ip) == "192.168.0.14", "only the address stays");
    Check(mango::DlnaDeviceName("TV 192.168.0.140", ip) == "TV 192.168.0.140", "another address stays");
}

void SearchMessage()
{
    const auto search = SsdpMessage::Search("urn:schemas-upnp-org:device:MediaRenderer:1", 2);
    Check(search.starts_with("M-SEARCH * HTTP/1.1\r\n"), "start line");
    Check(search.contains("HOST: 239.255.255.250:1900\r\n"), "host");
    Check(search.contains("MAN: \"ssdp:discover\"\r\n"), "man is quoted");
    Check(search.contains("MX: 2\r\n"), "mx");
    Check(search.ends_with("\r\n\r\n"), "ends with an empty line");
}

void UrlResolution()
{
    const std::string base = "http://10.0.0.5:1400/xml/device_description.xml";
    Check(DlnaUrl::Resolve(base, "/MediaRenderer/AVTransport/Control") ==
              "http://10.0.0.5:1400/MediaRenderer/AVTransport/Control",
        "host-relative");
    Check(DlnaUrl::Resolve(base, "upnp/control/AVTransport1") == "http://10.0.0.5:1400/xml/upnp/control/AVTransport1",
        "relative to the description's folder");
    Check(DlnaUrl::Resolve("http://10.0.0.5:1400", "ctl") == "http://10.0.0.5:1400/ctl", "base without a path");
    Check(DlnaUrl::Resolve(base, "HTTP://10.0.0.9/x") == "HTTP://10.0.0.9/x", "absolute stays");
    Check(DlnaUrl::Resolve("https://a/b", "c").empty(), "no http base");

    const auto parts = DlnaUrl::Split("http://10.0.0.5:1400/a?b=1");
    Check(parts && parts->origin == "http://10.0.0.5:1400" && parts->host == "10.0.0.5" && parts->path == "/a?b=1",
        "split");
    Check(DlnaUrl::Split("http://10.0.0.5")->path == "/", "split without a path");
    Check(!DlnaUrl::Split("http:///x").has_value(), "split without a host");
}

const char* kTvDescription = R"(<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0">
  <specVersion><major>1</major><minor>0</minor></specVersion>
  <device>
    <deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
    <friendlyName>[TV] Living Room</friendlyName>
    <manufacturer>Samsung Electronics</manufacturer>
    <modelName>UE55</modelName>
    <UDN>uuid:0ab1c2d3-tv</UDN>
    <serviceList>
      <service>
        <serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>
        <controlURL>/upnp/control/RenderingControl1</controlURL>
      </service>
      <service>
        <serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType>
        <controlURL>/upnp/control/ConnectionManager1</controlURL>
      </service>
      <service>
        <serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>
        <controlURL>/upnp/control/AVTransport1</controlURL>
      </service>
    </serviceList>
  </device>
</root>)";

void TvDescription()
{
    const auto device = DlnaDescription::ParseRenderer(kTvDescription, "http://192.168.1.20:9197/dmr");
    Check(device.has_value(), "renderer found");
    Check(device->name == "[TV] Living Room" && device->udn == "uuid:0ab1c2d3-tv", "name and UDN");
    Check(device->manufacturer == "Samsung Electronics" && device->modelName == "UE55", "model");
    Check(device->avTransportUrl == "http://192.168.1.20:9197/upnp/control/AVTransport1", "AVTransport URL");
    Check(device->avTransportType == "urn:schemas-upnp-org:service:AVTransport:1", "AVTransport type");
    Check(device->renderingControlUrl == "http://192.168.1.20:9197/upnp/control/RenderingControl1", "RenderingControl");
    Check(device->connectionManagerUrl == "http://192.168.1.20:9197/upnp/control/ConnectionManager1", "ConnectionManager");
    Check(device->location == "http://192.168.1.20:9197/dmr", "location kept");
}

// An AV receiver: the root device isn't the renderer, URLBase is set, and
// the elements carry a prefix.
const char* kReceiverDescription = R"(<?xml version="1.0"?>
<d:root xmlns:d="urn:schemas-upnp-org:device-1-0">
  <d:URLBase>http://192.168.1.30:8080/base/</d:URLBase>
  <d:device>
    <d:deviceType>urn:schemas-upnp-org:device:Basic:1</d:deviceType>
    <d:friendlyName>AVR</d:friendlyName>
    <d:UDN>uuid:root</d:UDN>
    <d:deviceList>
      <d:device>
        <d:deviceType>urn:schemas-upnp-org:device:MediaServer:1</d:deviceType>
        <d:UDN>uuid:server</d:UDN>
      </d:device>
      <d:device>
        <d:deviceType>urn:schemas-upnp-org:device:MediaRenderer:2</d:deviceType>
        <d:friendlyName>AVR Renderer</d:friendlyName>
        <d:UDN>uuid:renderer</d:UDN>
        <d:serviceList>
          <d:service>
            <d:serviceType>urn:schemas-upnp-org:service:AVTransport:2</d:serviceType>
            <d:controlURL>avt/control</d:controlURL>
          </d:service>
        </d:serviceList>
      </d:device>
    </d:deviceList>
  </d:device>
</d:root>)";

void NestedRenderer()
{
    const auto device = DlnaDescription::ParseRenderer(kReceiverDescription, "http://192.168.1.30:8080/desc.xml");
    Check(device.has_value(), "nested renderer found");
    Check(device->udn == "uuid:renderer" && device->name == "AVR Renderer", "the renderer, not the root");
    Check(device->avTransportUrl == "http://192.168.1.30:8080/base/avt/control", "resolved against URLBase");
    Check(device->renderingControlUrl.empty(), "missing service is empty");
}

void NotARenderer()
{
    const char* server = R"(<root><device>
        <deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType>
        <UDN>uuid:nas</UDN></device></root>)";
    Check(!DlnaDescription::ParseRenderer(server, "http://1.2.3.4/d").has_value(), "media server isn't a renderer");
    Check(!DlnaDescription::ParseRenderer("not xml <", "http://1.2.3.4/d").has_value(), "bad XML");
}

void Decimals()
{
    Check(DecimalText::Parse("4.004") == 4.004, "decimal");
    Check(DecimalText::Parse("12") == 12.0, "integer");
    Check(!DecimalText::Parse("").has_value() && !DecimalText::Parse("4,5").has_value(), "empty and comma");
    Check(!DecimalText::Parse("-1").has_value() && !DecimalText::Parse("1x").has_value(), "sign and trailing text");
}

void TimeSeekHeader()
{
    using mango::DlnaProtocol;
    Check(DlnaProtocol::ParseTimeSeekStart("npt=754.3-") == 754.3, "seconds");
    Check(DlnaProtocol::ParseTimeSeekStart("npt=00:12:34.5-") == 754.5, "h:m:s");
    Check(DlnaProtocol::ParseTimeSeekStart("npt=12:34-01:00:00") == 754.0, "m:s with an end");
    Check(!DlnaProtocol::ParseTimeSeekStart("bytes=0-").has_value(), "not npt");
    Check(!DlnaProtocol::ParseTimeSeekStart("npt=a-").has_value(), "not a time");
    Check(DlnaProtocol::TimeSeekReply(10.0, 5400.0) == "npt=10.000-5400.000/5400.000", "reply");
    Check(DlnaProtocol::ProtocolInfo() == "http-get:*:video/mpeg:" + std::string(DlnaProtocol::kContentFeatures),
        "protocolInfo");
}

void PlaylistKeys()
{
    Check(PlaylistTypes::Key(PlaylistType::Progressive) == "progressive", "progressive key");
    Check(PlaylistTypes::FromKey("hls") == PlaylistType::HLS, "hls from key");
    Check(!PlaylistTypes::FromKey("mp4").has_value(), "unknown key");
    Check(std::string_view(PlaylistTypes::Muxer(PlaylistType::Progressive)) == "hls", "progressive uses the hls muxer");
}

const char* kSegmentPlaylist = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:4\n#EXT-X-PLAYLIST-TYPE:EVENT\n"
                               "#EXTINF:4.000000,\nseg_00000.ts\n"
                               "#EXTINF:4.000000,\r\nseg_00001.ts\r\n"
                               "#EXTINF:2.500000,\n../escape.ts\n"
                               "#EXTINF:3.000000,\nseg_00003.ts\n";

void SegmentList()
{
    auto list = HlsSegmentList::Parse(kSegmentPlaylist);
    Check(list.segments.size() == 3, "unsafe name skipped");
    Check(!list.ended, "no ENDLIST yet");
    Check(list.segments[2].fileName == "seg_00003.ts" && list.segments[2].startSeconds == 10.5,
        "skipped segment still counts toward start times");
    Check(list.SegmentAt(0.0) == 0u && list.SegmentAt(4.0) == 1u && list.SegmentAt(11.0) == 2u, "segment at time");
    Check(!list.SegmentAt(13.5).has_value(), "past the converted part");

    list = HlsSegmentList::Parse(std::string(kSegmentPlaylist) + "#EXT-X-ENDLIST\n");
    Check(list.ended, "ENDLIST");
}

// A stream folder with segments "a", "b", "c" (4 s each), the first
// `listed` in the playlist.
struct FakeStreamFolder
{
    std::filesystem::path path = std::filesystem::temp_directory_path() / "mango-progressive-test";

    FakeStreamFolder()
    {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
        for (const char* name : {"a", "b", "c"})
        {
            std::ofstream(path / (std::string(name) + ".ts"), std::ios::binary) << name << name << name;
        }
    }
    ~FakeStreamFolder() { std::filesystem::remove_all(path); }

    void List(int listed, bool ended) const
    {
        std::ofstream playlist(path / "stream.m3u8", std::ios::binary);
        playlist << "#EXTM3U\n";
        for (int i = 0; i < listed; ++i)
        {
            playlist << "#EXTINF:4.0,\n" << static_cast<char>('a' + i) << ".ts\n";
        }
        if (ended)
        {
            playlist << "#EXT-X-ENDLIST\n";
        }
    }
};

struct ReadResult
{
    std::string bytes;
    ProgressiveReader::Step last = ProgressiveReader::Step::Wrote;
};

ReadResult ReadUntilStop(ProgressiveReader& reader)
{
    ReadResult result;
    const auto write = [&result](const char* data, std::size_t size)
    {
        result.bytes.append(data, size);
        return true;
    };
    for (int i = 0; i < 100 && result.last == ProgressiveReader::Step::Wrote; ++i)
    {
        result.last = reader.Next(write);
    }
    return result;
}

void ProgressiveJoinsSegments()
{
    FakeStreamFolder folder;
    bool current = true;
    const ProgressiveReader::StreamCheck check{.isCurrent = [&current] { return current; },
        .hasFailed = [] { return false; }};

    folder.List(2, false);
    ProgressiveReader reader(folder.path, 0.0, check);
    auto read = ReadUntilStop(reader);
    Check(read.bytes == "aaabbb" && read.last == ProgressiveReader::Step::Waiting, "joins finished segments, then waits");

    folder.List(3, true);
    read = ReadUntilStop(reader);
    Check(read.bytes == "ccc" && read.last == ProgressiveReader::Step::Ended, "continues with the next, ends at ENDLIST");

    ProgressiveReader seeking(folder.path, 5.0, check);
    Check(ReadUntilStop(seeking).bytes == "bbbccc", "starts at the segment containing the start");

    folder.List(1, false);
    ProgressiveReader ahead(folder.path, 9.0, check);
    Check(ReadUntilStop(ahead).last == ProgressiveReader::Step::Waiting, "waits for a start not converted yet");
    current = false;
    Check(ReadUntilStop(ahead).last == ProgressiveReader::Step::Gone, "gone once the stream is replaced");
}

void ProgressiveStopsOnFailure()
{
    FakeStreamFolder folder;
    folder.List(1, false);
    ProgressiveReader reader(folder.path, 0.0, {.isCurrent = [] { return true; }, .hasFailed = [] { return true; }});
    const auto read = ReadUntilStop(reader);
    Check(read.bytes == "aaa" && read.last == ProgressiveReader::Step::Ended, "ends after what a failed conversion wrote");

    ProgressiveReader closed(folder.path, 0.0, {.isCurrent = [] { return true; }, .hasFailed = [] { return false; }});
    const auto step = closed.Next([](const char*, std::size_t) { return false; });
    Check(step == ProgressiveReader::Step::Wrote, "opening a segment writes nothing yet");
    Check(closed.Next([](const char*, std::size_t) { return false; }) == ProgressiveReader::Step::Gone,
        "gone when the client stops reading");
}

void ClockTimes()
{
    using mango::DlnaProtocol;
    Check(DlnaProtocol::FormatClockTime(5457.25) == "1:30:57.250", "format");
    Check(DlnaProtocol::FormatClockTime(0) == "0:00:00.000", "format zero");
    Check(DlnaProtocol::ParseClockTime("1:30:57.250") == 5457.25, "parse");
    Check(!DlnaProtocol::ParseClockTime("NOT_IMPLEMENTED").has_value(), "not implemented");
}

void SoapMessages()
{
    using mango::DlnaSoap;
    const auto envelope = DlnaSoap::Envelope(
        "urn:schemas-upnp-org:service:AVTransport:1", "SetAVTransportURI", {{"InstanceID", "0"}, {"CurrentURI", "a&b"}});
    Check(envelope.contains(R"(<u:SetAVTransportURI xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">)"), "action");
    Check(envelope.contains("<InstanceID>0</InstanceID><CurrentURI>a&amp;b</CurrentURI>"), "arguments in order, escaped");

    const auto ok = DlnaSoap::ParseResponse(R"(<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>
        <u:GetTransportInfoResponse xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">
        <CurrentTransportState>PLAYING</CurrentTransportState></u:GetTransportInfoResponse></s:Body></s:Envelope>)",
        true);
    Check(ok.Ok() && ok.Value("CurrentTransportState") == "PLAYING", "out argument");

    const auto fault = DlnaSoap::ParseResponse(R"(<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>
        <s:Fault><detail><UPnPError xmlns="urn:schemas-upnp-org:control-1-0"><errorCode>701</errorCode>
        </UPnPError></detail></s:Fault></s:Body></s:Envelope>)",
        false);
    Check(fault.status == mango::DlnaSoapResult::Status::Fault && fault.errorCode == 701, "fault");
    Check(DlnaSoap::ParseResponse("<html>", false).status == mango::DlnaSoapResult::Status::Unreachable, "not SOAP");
}

void DidlItem()
{
    const auto didl = mango::DlnaDidl::Item({.title = "Tom & Jerry",
        .url = "http://10.0.0.2:8080/stream/abc/stream.ts?start=10.000",
        .coverUrl = "http://10.0.0.2:8080/cover/abc",
        .durationSeconds = 61.5});
    Check(didl.starts_with("<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\""), "root");
    Check(didl.contains("<dc:title>Tom &amp; Jerry</dc:title>"), "title escaped");
    Check(didl.contains("<upnp:class>object.item.videoItem</upnp:class>"), "class");
    Check(didl.contains(R"(<upnp:albumArtURI dlna:profileID="JPEG_TN">http://10.0.0.2:8080/cover/abc</upnp:albumArtURI>)"),
        "poster");
    Check(didl.contains(R"(duration="0:01:01.500")"), "duration");
    Check(didl.contains(R"(protocolInfo="http-get:*:video/mpeg:DLNA.ORG_OP=10;)"), "protocolInfo");
    Check(!mango::DlnaDidl::Item({.title = "x", .url = "u"}).contains("albumArtURI"), "no poster");
}

// A renderer's AVTransport on 127.0.0.1/avt. Refuses the first
// `refusePlays` Play actions with 701, as a TV still loading does.
class FakeRenderer
{
   public:
    explicit FakeRenderer(int refusePlays) : m_refusePlays(refusePlays)
    {
        m_server.Post("/avt", [this](const httplib::Request& req, httplib::Response& res) { Answer(req, res); });
        m_port = m_server.bind_to_any_port("127.0.0.1");
        m_thread = std::thread([this] { m_server.listen_after_bind(); });
        m_server.wait_until_ready();
    }
    ~FakeRenderer()
    {
        m_server.stop();
        m_thread.join();
    }

    [[nodiscard]] mango::DlnaDevice Device() const
    {
        return {.name = "Fake TV",
            .udn = "uuid:fake",
            .ipAddress = "127.0.0.1",
            .avTransportUrl = std::format("http://127.0.0.1:{}/avt", m_port),
            .avTransportType = "urn:schemas-upnp-org:service:AVTransport:1"};
    }

    [[nodiscard]] std::vector<std::string> Actions()
    {
        std::lock_guard lock(m_mutex);
        return m_actions;
    }
    [[nodiscard]] std::string LastUri()
    {
        std::lock_guard lock(m_mutex);
        return m_lastUri;
    }

   private:
    static std::string Response(const std::string& action, const std::string& values)
    {
        return std::format(R"(<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/">)"
                           R"(<s:Body><u:{}Response xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">{})"
                           R"(</u:{}Response></s:Body></s:Envelope>)",
            action, values, action);
    }

    void Answer(const httplib::Request& req, httplib::Response& res)
    {
        auto action = req.get_header_value("SOAPACTION");
        action = action.substr(action.find('#') + 1);
        action.pop_back();  // the closing quote

        std::lock_guard lock(m_mutex);
        m_actions.push_back(action);
        if (action == "SetAVTransportURI")
        {
            const auto start = req.body.find("<CurrentURI>") + 12;
            m_lastUri = req.body.substr(start, req.body.find("</CurrentURI>") - start);
        }
        if (action == "Play" && m_refusePlays-- > 0)
        {
            res.status = 500;
            res.set_content(R"(<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><s:Fault>)"
                            "<detail><UPnPError><errorCode>701</errorCode></UPnPError></detail>"
                            "</s:Fault></s:Body></s:Envelope>",
                "text/xml");
            return;
        }
        std::string values;
        if (action == "GetTransportInfo")
        {
            values = "<CurrentTransportState>PAUSED_PLAYBACK</CurrentTransportState>";
        }
        else if (action == "GetPositionInfo")
        {
            values = "<TrackDuration>0:01:00</TrackDuration><TrackURI>http://x/stream/abc/stream.ts?start=5.000</TrackURI>"
                     "<RelTime>0:00:10.500</RelTime>";
        }
        res.set_content(Response(action, values), "text/xml");
    }

    httplib::Server m_server;
    std::thread m_thread;
    int m_port = 0;
    std::mutex m_mutex;
    int m_refusePlays;
    std::vector<std::string> m_actions;
    std::string m_lastUri;
};

void ControlLoadsAndPlays()
{
    FakeRenderer renderer(2);
    const auto device = renderer.Device();
    const auto result = mango::DlnaControl::Load(device, {.title = "t", .url = "http://x/stream/abc/stream.ts?start=5.000"});
    Check(result == mango::DlnaCommandResult::Success, "load succeeds after the TV is ready");
    Check(renderer.Actions() == std::vector<std::string>{"SetAVTransportURI", "Play", "Play", "Play"},
        "Play retried while refused");
    Check(renderer.LastUri() == "http://x/stream/abc/stream.ts?start=5.000", "URI sent");

    const auto status = mango::DlnaControl::QueryStatus(device);
    Check(status.state == "PAUSED_PLAYBACK", "transport state");
    Check(status.positionSeconds == 10.5 && status.durationSeconds == 60.0, "position and duration");
    Check(status.trackUri == "http://x/stream/abc/stream.ts?start=5.000", "track URI");
    Check(mango::DlnaControl::Pause(device) == mango::DlnaCommandResult::Success, "pause");
}

void ControlUnreachable()
{
    mango::DlnaDevice gone{.name = "Gone",
        .udn = "uuid:gone",
        .ipAddress = "127.0.0.1",
        .avTransportUrl = "http://127.0.0.1:9/avt",
        .avTransportType = "urn:schemas-upnp-org:service:AVTransport:1"};
    Check(mango::DlnaControl::Stop(gone) == mango::DlnaCommandResult::Unreachable, "unreachable");
    Check(mango::DlnaControl::QueryStatus(gone).state.empty(), "no state when unreachable");
}

void ServerMessages()
{
    const SsdpMessage::Advertisement ad{"upnp:rootdevice", "uuid:abc::upnp:rootdevice"};
    const auto alive = SsdpMessage::Alive(ad, "http://10.0.0.2:8080/dlna/description.xml", 1800);
    auto parsed = SsdpMessage::Parse(alive);
    Check(parsed && parsed->startLine == "NOTIFY * HTTP/1.1", "alive start line");
    Check(parsed->Header("nts") == "ssdp:alive" && parsed->Header("nt") == "upnp:rootdevice", "alive NT and NTS");
    Check(parsed->Header("cache-control") == "max-age=1800", "max-age");
    Check(parsed->Header("location") == "http://10.0.0.2:8080/dlna/description.xml", "location");
    Check(parsed->Header("usn") == "uuid:abc::upnp:rootdevice", "usn");
    Check(parsed->Header("server").ends_with(" UPnP/1.0 Mango/1.0"), "server header");

    parsed = SsdpMessage::Parse(SsdpMessage::ByeBye(ad));
    Check(parsed->Header("nts") == "ssdp:byebye" && parsed->Header("location").empty(), "byebye");

    parsed = SsdpMessage::Parse(SsdpMessage::SearchReply(ad, "http://x/d.xml", 1800));
    Check(parsed->IsSearchReply() && parsed->Header("st") == "upnp:rootdevice", "search reply");
    Check(parsed->headers.contains("ext"), "EXT header");

    Check(SsdpMessage::Parse(SsdpMessage::Search("ssdp:all", 2))->IsSearch(), "M-SEARCH is a search");
    Check(!SsdpMessage::Parse("M-SEARCH * HTTP/1.1\r\nST: ssdp:all\r\n\r\n")->IsSearch(), "a search needs MAN");
    Check(!SsdpMessage::Parse(alive)->IsSearch(), "NOTIFY isn't a search");
}

void SearchMatching()
{
    using mango::SsdpAdvertiser;
    const auto ads = SsdpAdvertiser::Advertisements("uuid:abc");
    Check(ads.size() == 5, "five advertisements");
    Check(SsdpAdvertiser::Matching("ssdp:all", ads).size() == 5, "ssdp:all");
    const auto device = SsdpAdvertiser::Matching("urn:schemas-upnp-org:device:MediaServer:1", ads);
    Check(device.size() == 1 && device[0].usn == "uuid:abc::urn:schemas-upnp-org:device:MediaServer:1", "device type");
    const auto uuid = SsdpAdvertiser::Matching("uuid:abc", ads);
    Check(uuid.size() == 1 && uuid[0].usn == "uuid:abc", "own UUID");
    Check(SsdpAdvertiser::Matching("urn:schemas-upnp-org:device:MediaRenderer:1", ads).empty(), "not a renderer");
}

void ServerUuid()
{
    const auto uuid = mango::DlnaServerIdentity::UuidFromHex("0123456789abcdef0123456789abcdef");
    Check(uuid == "01234567-89ab-4def-8123-456789abcdef", "version 4 UUID from hex");
}

void ServerDescriptions()
{
    using mango::DlnaServerDescription;
    pugi::xml_document device;
    Check(device.load_string(
              DlnaServerDescription::Device({.uuid = "u-1", .name = "Mango on <Den>"}).c_str()),
        "device description parses");
    const auto node = device.child("root").child("device");
    Check(std::string(node.child_value("deviceType")) == "urn:schemas-upnp-org:device:MediaServer:1", "device type");
    Check(std::string(node.child_value("friendlyName")) == "Mango on <Den>", "name escaped and read back");
    Check(std::string(node.child_value("UDN")) == "uuid:u-1", "UDN");
    int services = 0;
    for (const auto& service : node.child("serviceList").children("service"))
    {
        ++services;
        Check(std::string(service.child_value("controlURL")).starts_with("/dlna/control/"), "control URL");
    }
    Check(services == 2, "two services");

    pugi::xml_document directory;
    Check(directory.load_string(DlnaServerDescription::ContentDirectory().c_str()), "ContentDirectory SCPD parses");
    const auto browse = directory.child("scpd").child("actionList").find_child(
        [](const pugi::xml_node& action) { return std::string(action.child_value("name")) == "Browse"; });
    Check(browse && std::distance(browse.child("argumentList").begin(), browse.child("argumentList").end()) == 10,
        "Browse with ten arguments");

    pugi::xml_document manager;
    Check(manager.load_string(DlnaServerDescription::ConnectionManager().c_str()), "ConnectionManager SCPD parses");
}

// Movies (two videos, a "Kids" subfolder with one), Added Manually (one),
// and a paired device's library, which is left out.
mango::LibraryState FakeLibrary()
{
    mango::LibraryState state;
    const auto entry = [](const char* hash, const char* title, const char* cover)
    {
        mango::LibraryEntry e;
        e.fastHash = hash;
        e.title = title;
        e.coverPath = cover;
        e.durationSeconds = 600.0;
        return e;
    };
    state.entries = {entry("h1", "Alien", "/c/h1.jpg"), entry("h2", "Brazil", ""), entry("h3", "Coco", ""),
        entry("h4", "Home video", ""), entry("remote:p:h5", "Theirs", "")};
    state.sections = {
        {.sectionId = "manual", .kind = "manual", .breadcrumb = {}, .parentSectionId = "", .fastHashes = {"h4"}},
        {.sectionId = "f1", .kind = "folder", .breadcrumb = {"Movies"}, .parentSectionId = "", .fastHashes = {"h1", "h2"}},
        {.sectionId = "f1/Kids", .kind = "folder", .breadcrumb = {"Movies", "Kids"}, .parentSectionId = "f1",
            .fastHashes = {"h3"}},
        {.sectionId = "remote:p", .kind = "remote", .breadcrumb = {"Mum's PC"}, .parentSectionId = "",
            .fastHashes = {"remote:p:h5"}},
    };
    return state;
}

void LibraryTree()
{
    const mango::DlnaLibraryTree tree(FakeLibrary());
    const auto* root = tree.Find("0");
    Check(root && root->children == std::vector<std::string>{"s:manual", "s:f1"}, "local top-level folders only");
    const auto* movies = tree.Find("s:f1");
    Check(movies && movies->title == "Movies" && movies->parentId == "0", "folder title and parent");
    Check(movies->children == std::vector<std::string>{"s:f1/Kids", "v:h1", "v:h2"}, "subfolders first, then videos");
    Check(tree.Find("s:manual")->title == "Added Manually", "manual section title");
    const auto* coco = tree.Find("v:h3");
    Check(coco && coco->parentId == "s:f1/Kids" && coco->entry && coco->entry->title == "Coco", "video node");
    Check(!tree.Find("s:remote:p") && !tree.Find("v:remote:p:h5"), "paired library left out");

    auto changed = FakeLibrary();
    changed.sections[1].fastHashes.pop_back();
    Check(mango::DlnaLibraryTree(std::move(changed)).UpdateId() != tree.UpdateId(), "update id follows changes");
    Check(mango::DlnaLibraryTree(FakeLibrary()).UpdateId() == tree.UpdateId(), "update id is stable");
}

mango::DlnaSoapResult BrowseRequest(const std::string& id, const std::string& flag, const std::string& start = "0",
    const std::string& count = "0")
{
    mango::DlnaSoapResult request;
    request.status = mango::DlnaSoapResult::Status::Ok;
    request.values = {{"ObjectID", id}, {"BrowseFlag", flag}, {"StartingIndex", start}, {"RequestedCount", count}};
    return request;
}

// The out arguments of a reply body.
mango::DlnaSoapResult Parsed(const mango::DlnaControlReply& reply)
{
    return mango::DlnaSoap::ParseResponse(reply.body, reply.status == 200);
}

void BrowseLibrary()
{
    using mango::DlnaContentDirectory;
    const mango::DlnaLibraryTree tree(FakeLibrary());
    const std::string base = "http://10.0.0.2:8080";

    auto result = Parsed(DlnaContentDirectory::Handle("Browse", BrowseRequest("s:f1", "BrowseDirectChildren"), tree, base));
    Check(result.Ok() && result.Value("NumberReturned") == "3" && result.Value("TotalMatches") == "3", "children counts");
    const auto didl = result.Value("Result");
    Check(didl.contains(R"(<container id="s:f1/Kids" parentID="s:f1" restricted="1" searchable="0" childCount="1">)"),
        "subfolder container");
    Check(didl.contains("<res protocolInfo=\"http-get:*:video/mpeg:") &&
              didl.contains(">http://10.0.0.2:8080/dlna/item/h1.ts</res>"),
        "item res URL");
    Check(didl.contains(">http://10.0.0.2:8080/dlna/cover/h1</upnp:albumArtURI>"), "cover when there is one");
    Check(didl.contains(R"(duration="0:10:00.000")"), "duration");
    Check(result.Value("UpdateID") == std::to_string(tree.UpdateId()), "update id");

    result = Parsed(DlnaContentDirectory::Handle("Browse", BrowseRequest("s:f1", "BrowseDirectChildren", "1", "1"), tree, base));
    Check(result.Value("NumberReturned") == "1" && result.Value("TotalMatches") == "3" &&
              result.Value("Result").contains(R"(id="v:h1")") && !result.Value("Result").contains(R"(id="v:h2")"),
        "paging");

    result = Parsed(DlnaContentDirectory::Handle("Browse", BrowseRequest("0", "BrowseMetadata"), tree, base));
    Check(result.Value("NumberReturned") == "1" && result.Value("Result").contains(R"(<container id="0" parentID="-1")"),
        "root metadata");

    auto reply = DlnaContentDirectory::Handle("Browse", BrowseRequest("s:nope", "BrowseDirectChildren"), tree, base);
    Check(reply.status == 500 && mango::DlnaSoap::ParseResponse(reply.body, false).errorCode == 701, "no such object");
    reply = DlnaContentDirectory::Handle("Browse", BrowseRequest("0", "Sideways"), tree, base);
    Check(mango::DlnaSoap::ParseResponse(reply.body, false).errorCode == 402, "bad browse flag");
    reply = DlnaContentDirectory::Handle("Search", BrowseRequest("0", ""), tree, base);
    Check(mango::DlnaSoap::ParseResponse(reply.body, false).errorCode == 401, "unknown action");
    Check(Parsed(DlnaContentDirectory::Handle("GetSystemUpdateID", {}, tree, base)).Value("Id") ==
              std::to_string(tree.UpdateId()),
        "GetSystemUpdateID");
}

void ConnectionManagerActions()
{
    using mango::DlnaConnectionManager;
    auto result = Parsed(DlnaConnectionManager::Handle("GetProtocolInfo", {}));
    Check(result.Ok() && result.Value("Source") == mango::DlnaProtocol::ProtocolInfo() && result.Value("Sink").empty(),
        "protocol info");
    Check(Parsed(DlnaConnectionManager::Handle("GetCurrentConnectionIDs", {})).Value("ConnectionIDs") == "0",
        "connection ids");
    mango::DlnaSoapResult info;
    info.values = {{"ConnectionID", "0"}};
    Check(Parsed(DlnaConnectionManager::Handle("GetCurrentConnectionInfo", info)).Value("Direction") == "Output",
        "connection info");
    info.values = {{"ConnectionID", "7"}};
    Check(DlnaConnectionManager::Handle("GetCurrentConnectionInfo", info).status == 500, "unknown connection");
}

void ServerSoapHelpers()
{
    using mango::DlnaSoap;
    Check(DlnaSoap::ActionName("\"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"") == "Browse", "action name");
    Check(DlnaSoap::ActionName("nothing").empty(), "no action name");
    const auto request = DlnaSoap::ParseRequest(DlnaSoap::Envelope(
        "urn:schemas-upnp-org:service:ContentDirectory:1", "Browse", {{"ObjectID", "s:a&b"}, {"BrowseFlag", "BrowseMetadata"}}));
    Check(request.Ok() && request.Value("ObjectID") == "s:a&b", "request arguments");
}

}  // namespace

std::vector<TestCase> DlnaTestCases()
{
    return {
        {"dlna: SSDP search reply", SearchReplyParses},
        {"dlna: SSDP notify", NotifyIsNotAReply},
        {"dlna: SSDP search message", SearchMessage},
        {"dlna: device name without its address", DeviceNameWithoutAddress},
        {"dlna: URLs", UrlResolution},
        {"dlna: TV description", TvDescription},
        {"dlna: nested renderer", NestedRenderer},
        {"dlna: not a renderer", NotARenderer},
        {"dlna: decimals", Decimals},
        {"dlna: time seek header", TimeSeekHeader},
        {"dlna: playlist keys", PlaylistKeys},
        {"dlna: segment list", SegmentList},
        {"dlna: progressive stream joins segments", ProgressiveJoinsSegments},
        {"dlna: progressive stream stops", ProgressiveStopsOnFailure},
        {"dlna: clock times", ClockTimes},
        {"dlna: SOAP messages", SoapMessages},
        {"dlna: DIDL-Lite item", DidlItem},
        {"dlna: control loads and plays", ControlLoadsAndPlays},
        {"dlna: control unreachable", ControlUnreachable},
        {"dlna server: SSDP messages", ServerMessages},
        {"dlna server: search matching", SearchMatching},
        {"dlna server: UUID", ServerUuid},
        {"dlna server: descriptions", ServerDescriptions},
        {"dlna server: library tree", LibraryTree},
        {"dlna server: browse", BrowseLibrary},
        {"dlna server: connection manager", ConnectionManagerActions},
        {"dlna server: SOAP helpers", ServerSoapHelpers},
    };
}

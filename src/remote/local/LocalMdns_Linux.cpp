// LocalAnnouncer and LocalBrowser on Linux, with the mdns library: a small
// responder on port 5353 that answers queries for _mango._tcp (next to
// Avahi when it runs: both sockets share the port), and a browser that asks
// every few seconds from its own port and keeps what answers. Avahi's own
// D-Bus API, where it runs, is a later step.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <mdns.h>

#include "../../log/Log.hpp"
#include "../../server/NetworkUtils.hpp"
#include "LocalAnnouncer.hpp"
#include "LocalBrowser.hpp"

namespace mango::remote
{

namespace
{

constexpr std::string_view kServiceName = "_mango._tcp.local.";
constexpr std::string_view kServicesQuery = "_services._dns-sd._udp.local.";
constexpr std::size_t kBufferSize = 2048;
constexpr auto kListenTimeout = std::chrono::milliseconds(500);
constexpr auto kQueryInterval = std::chrono::seconds(10);
constexpr auto kForgetAfter = std::chrono::seconds(35);

// The class of this device's own records: Internet, with the cache-flush
// bit (the flush bit alone is class 0, which other responders drop).
constexpr std::uint16_t kFlushedInternetClass = MDNS_CLASS_IN | MDNS_CACHE_FLUSH;

mdns_string_t Str(const std::string& text) { return {text.c_str(), text.size()}; }

std::string HostLabel()
{
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) != 0 || name[0] == '\0')
    {
        return "mango";
    }
    std::string host(name);
    const auto dot = host.find('.');
    return dot == std::string::npos ? host : host.substr(0, dot);
}

// Waits up to timeout for sock to be readable.
bool WaitReadable(int sock, std::chrono::milliseconds timeout)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(sock, &set);
    timeval wait{.tv_sec = 0, .tv_usec = static_cast<suseconds_t>(timeout.count() * 1000)};
    return select(sock + 1, &set, nullptr, nullptr, &wait) > 0;
}

std::string NameAt(const void* data, std::size_t size, std::size_t offset)
{
    char buffer[256];
    const auto name = mdns_string_extract(data, size, &offset, buffer, sizeof(buffer));
    return std::string(name.str, name.length);
}

// ---- Announcing ---------------------------------------------------------------

class LinuxAnnouncer final : public LocalAnnouncer
{
   public:
    ~LinuxAnnouncer() override { Stop(); }

    void Announce(const LocalAnnouncement& announcement) override
    {
        {
            std::lock_guard lock(m_mutex);
            BuildLocked(announcement);
        }
        if (!m_thread.joinable())
        {
            m_running = true;
            m_thread = std::thread([this] { Run(); });
        }
        m_announceNow = true;
    }

    void Stop() override
    {
        if (!m_thread.joinable())
        {
            return;
        }
        m_running = false;
        m_thread.join();
    }

   private:
    // Every string a record points into lives here.
    struct Records
    {
        std::string service = std::string(kServiceName);
        std::string instance;
        std::string host;
        std::vector<std::pair<std::string, std::string>> txt;
        sockaddr_in address{};
        std::uint16_t port = 0;
    };

    void BuildLocked(const LocalAnnouncement& announcement)
    {
        m_records.instance = announcement.InstanceName() + "." + std::string(kServiceName);
        m_records.host = HostLabel() + ".local.";
        m_records.port = announcement.port;
        m_records.txt.clear();
        for (const auto& [key, value] : announcement.Txt())
        {
            m_records.txt.emplace_back(key, value);
        }
        m_records.address = {};
        m_records.address.sin_family = AF_INET;
        inet_pton(AF_INET, NetworkUtils::GetLanIPAddress().c_str(), &m_records.address.sin_addr);
    }

    void Run()
    {
        sockaddr_in bind{};
        bind.sin_family = AF_INET;
        bind.sin_addr.s_addr = INADDR_ANY;
        bind.sin_port = htons(MDNS_PORT);
        const int sock = mdns_socket_open_ipv4(&bind);
        if (sock < 0)
        {
            Log::Warning(LogCategory::Remote, "local: can't listen on mDNS port {}", MDNS_PORT);
            return;
        }

        std::vector<std::uint32_t> buffer(kBufferSize / sizeof(std::uint32_t));
        while (m_running)
        {
            if (m_announceNow.exchange(false))
            {
                Send(sock, buffer, false);
            }
            if (WaitReadable(sock, kListenTimeout))
            {
                mdns_socket_listen(sock, buffer.data(), kBufferSize, &OnQuestion, this);
            }
        }
        Send(sock, buffer, true);
        mdns_socket_close(sock);
    }

    // PTR first, then SRV, A and TXT as additional records.
    void Send(int sock, std::vector<std::uint32_t>& buffer, bool goodbye)
    {
        std::lock_guard lock(m_mutex);
        const auto records = Additional();
        const auto ptr = PtrRecord();
        if (goodbye)
        {
            mdns_goodbye_multicast(sock, buffer.data(), kBufferSize, ptr, nullptr, 0, records.data(), records.size());
        }
        else
        {
            mdns_announce_multicast(sock, buffer.data(), kBufferSize, ptr, nullptr, 0, records.data(), records.size());
        }
    }

    [[nodiscard]] mdns_record_t PtrRecord() const
    {
        mdns_record_t ptr{};
        ptr.name = Str(m_records.service);
        ptr.type = MDNS_RECORDTYPE_PTR;
        ptr.data.ptr.name = Str(m_records.instance);
        return ptr;
    }

    [[nodiscard]] std::vector<mdns_record_t> Additional() const
    {
        std::vector<mdns_record_t> records;
        mdns_record_t srv{};
        srv.name = Str(m_records.instance);
        srv.type = MDNS_RECORDTYPE_SRV;
        srv.data.srv.port = m_records.port;
        srv.data.srv.name = Str(m_records.host);
        srv.rclass = kFlushedInternetClass;
        records.push_back(srv);

        mdns_record_t a{};
        a.name = Str(m_records.host);
        a.type = MDNS_RECORDTYPE_A;
        a.data.a.addr = m_records.address;
        a.rclass = kFlushedInternetClass;
        records.push_back(a);

        for (const auto& [key, value] : m_records.txt)
        {
            mdns_record_t txt{};
            txt.name = Str(m_records.instance);
            txt.type = MDNS_RECORDTYPE_TXT;
            txt.data.txt.key = Str(key);
            txt.data.txt.value = Str(value);
            txt.rclass = kFlushedInternetClass;
            records.push_back(txt);
        }
        return records;
    }

    static int OnQuestion(int sock, const sockaddr* from, std::size_t addrlen, mdns_entry_type_t entry,
        std::uint16_t queryId, std::uint16_t rtype, std::uint16_t rclass, std::uint32_t, const void* data,
        std::size_t size, std::size_t nameOffset, std::size_t, std::size_t, std::size_t, void* userData)
    {
        if (entry != MDNS_ENTRYTYPE_QUESTION)
        {
            return 0;
        }
        auto* self = static_cast<LinuxAnnouncer*>(userData);
        const auto name = NameAt(data, size, nameOffset);
        const bool unicast = (rclass & MDNS_UNICAST_RESPONSE) != 0;
        self->Answer(sock, from, addrlen, queryId, rtype, name, unicast);
        return 0;
    }

    void Answer(int sock, const sockaddr* from, std::size_t addrlen, std::uint16_t queryId, std::uint16_t rtype,
        const std::string& name, bool unicast)
    {
        std::lock_guard lock(m_mutex);
        if (m_records.port == 0)
        {
            return;
        }

        mdns_record_t answer{};
        std::string servicesAnswer;
        if (name == kServicesQuery && (rtype == MDNS_RECORDTYPE_PTR || rtype == MDNS_RECORDTYPE_ANY))
        {
            answer.name = Str(name);
            answer.type = MDNS_RECORDTYPE_PTR;
            answer.data.ptr.name = Str(m_records.service);
        }
        else if (name == m_records.service && (rtype == MDNS_RECORDTYPE_PTR || rtype == MDNS_RECORDTYPE_ANY))
        {
            answer = PtrRecord();
        }
        else if (name == m_records.instance)
        {
            answer = Additional().front();
        }
        else
        {
            return;
        }

        const auto additional = Additional();
        std::vector<std::uint32_t> buffer(kBufferSize / sizeof(std::uint32_t));
        if (unicast)
        {
            mdns_query_answer_unicast(sock, from, addrlen, buffer.data(), kBufferSize, queryId,
                static_cast<mdns_record_type_t>(rtype), name.c_str(), name.size(), answer, nullptr, 0,
                additional.data(), additional.size());
        }
        else
        {
            mdns_query_answer_multicast(
                sock, buffer.data(), kBufferSize, answer, nullptr, 0, additional.data(), additional.size());
        }
    }

    std::mutex m_mutex;
    Records m_records;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_announceNow{false};
};

// ---- Browsing -----------------------------------------------------------------

class LinuxBrowser final : public LocalBrowser
{
   public:
    ~LinuxBrowser() override { Stop(); }

    void Start(Handler handler) override
    {
        if (m_thread.joinable())
        {
            return;
        }
        m_handler = std::move(handler);
        m_running = true;
        m_thread = std::thread([this] { Run(); });
    }

    void Stop() override
    {
        if (!m_thread.joinable())
        {
            return;
        }
        m_running = false;
        m_thread.join();
        m_handler = nullptr;
    }

   private:
    using Clock = std::chrono::steady_clock;

    struct Instance
    {
        std::uint16_t port = 0;
        std::string host;
        std::string fromAddress;
        std::map<std::string, std::string> txt;
        Clock::time_point seen;
    };

    void Run()
    {
        const int sock = mdns_socket_open_ipv4(nullptr);
        if (sock < 0)
        {
            Log::Warning(LogCategory::Remote, "local: can't open an mDNS socket to browse");
            return;
        }

        std::vector<std::uint32_t> buffer(kBufferSize / sizeof(std::uint32_t));
        auto nextQuery = Clock::now();
        while (m_running)
        {
            if (Clock::now() >= nextQuery)
            {
                mdns_query_send(sock, MDNS_RECORDTYPE_PTR, kServiceName.data(), kServiceName.size(), buffer.data(),
                    kBufferSize, 0);
                nextQuery = Clock::now() + kQueryInterval;
                Expire();
            }
            if (WaitReadable(sock, kListenTimeout))
            {
                mdns_query_recv(sock, buffer.data(), kBufferSize, &OnRecord, this, 0);
                Publish();
            }
        }
        mdns_socket_close(sock);
    }

    static int OnRecord(int, const sockaddr* from, std::size_t, mdns_entry_type_t entry, std::uint16_t,
        std::uint16_t rtype, std::uint16_t, std::uint32_t ttl, const void* data, std::size_t size,
        std::size_t nameOffset, std::size_t, std::size_t recordOffset, std::size_t recordLength, void* userData)
    {
        if (entry == MDNS_ENTRYTYPE_QUESTION)
        {
            return 0;
        }
        auto* self = static_cast<LinuxBrowser*>(userData);
        self->Read(from, rtype, ttl, data, size, NameAt(data, size, nameOffset), recordOffset, recordLength);
        return 0;
    }

    void Read(const sockaddr* from, std::uint16_t rtype, std::uint32_t ttl, const void* data, std::size_t size,
        const std::string& name, std::size_t offset, std::size_t length)
    {
        char buffer[256];
        if (rtype == MDNS_RECORDTYPE_PTR && name == kServiceName)
        {
            const auto instance = mdns_record_parse_ptr(data, size, offset, length, buffer, sizeof(buffer));
            const std::string instanceName(instance.str, instance.length);
            if (ttl == 0)
            {
                m_instances.erase(instanceName);
                return;
            }
            auto& found = m_instances[instanceName];
            found.seen = Clock::now();
            found.fromAddress = FromAddress(from);
        }
        else if (rtype == MDNS_RECORDTYPE_SRV)
        {
            const auto srv = mdns_record_parse_srv(data, size, offset, length, buffer, sizeof(buffer));
            auto& found = m_instances[name];
            found.port = srv.port;
            found.host = std::string(srv.name.str, srv.name.length);
            found.seen = Clock::now();
        }
        else if (rtype == MDNS_RECORDTYPE_TXT)
        {
            mdns_record_txt_t txt[16];
            const auto count = mdns_record_parse_txt(data, size, offset, length, txt, 16);
            auto& found = m_instances[name];
            for (std::size_t i = 0; i < count; ++i)
            {
                found.txt[std::string(txt[i].key.str, txt[i].key.length)] =
                    std::string(txt[i].value.str, txt[i].value.length);
            }
        }
        else if (rtype == MDNS_RECORDTYPE_A)
        {
            sockaddr_in address{};
            mdns_record_parse_a(data, size, offset, length, &address);
            char text[INET_ADDRSTRLEN] = {};
            if (inet_ntop(AF_INET, &address.sin_addr, text, sizeof(text)))
            {
                m_hosts[name] = text;
            }
        }
    }

    static std::string FromAddress(const sockaddr* from)
    {
        if (from == nullptr || from->sa_family != AF_INET)
        {
            return {};
        }
        char text[INET_ADDRSTRLEN] = {};
        const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(from);
        return inet_ntop(AF_INET, &ipv4->sin_addr, text, sizeof(text)) ? text : std::string();
    }

    void Expire()
    {
        const auto now = Clock::now();
        std::erase_if(m_instances, [&](const auto& item) { return now - item.second.seen > kForgetAfter; });
        Publish();
    }

    void Publish()
    {
        std::map<std::string, NearbyMango> byId;
        for (const auto& [name, instance] : m_instances)
        {
            const auto announced = LocalAnnouncement::FromTxt(instance.txt, instance.port);
            const auto host = m_hosts.find(instance.host);
            const auto address = host != m_hosts.end() ? host->second : instance.fromAddress;
            if (announced && !address.empty())
            {
                byId.try_emplace(announced->deviceId, NearbyMango{*announced, address});
            }
        }
        std::vector<NearbyMango> devices;
        for (auto& [id, device] : byId)
        {
            devices.push_back(std::move(device));
        }
        if (devices != m_published && m_handler)
        {
            m_published = devices;
            m_handler(devices);
        }
    }

    Handler m_handler;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::map<std::string, Instance> m_instances;
    std::map<std::string, std::string> m_hosts;
    std::vector<NearbyMango> m_published;
};

}  // namespace

std::unique_ptr<LocalAnnouncer> LocalAnnouncer::Create() { return std::make_unique<LinuxAnnouncer>(); }

std::unique_ptr<LocalBrowser> LocalBrowser::Create() { return std::make_unique<LinuxBrowser>(); }

}  // namespace mango::remote

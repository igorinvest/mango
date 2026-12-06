// BrowseChromecasts on macOS, iOS and tvOS: the system's DNS-SD
// (mDNSResponder), driven on a serial dispatch queue like
// remote/local/LocalDnsSd_Apple.cpp. Each receiver found is resolved for its
// port and TXT ("fn", "id"), then its host for an IPv4 address. The app
// declares "_googlecast._tcp" in NSBonjourServices.

#include "ChromecastBrowse.hpp"

#include <dispatch/dispatch.h>
#include <dns_sd.h>

#include <arpa/inet.h>
#include <netinet/in.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>

#include "../log/Log.hpp"

namespace mango
{

namespace
{

constexpr const char* kServiceType = "_googlecast._tcp";

void RunOnQueue(dispatch_queue_t queue, std::function<void()> work)
{
    dispatch_sync_f(queue, &work, [](void* context) { (*static_cast<std::function<void()>*>(context))(); });
}

std::string TxtValue(std::uint16_t length, const unsigned char* txt, const char* key)
{
    std::uint8_t valueLength = 0;
    const void* value = TXTRecordGetValuePtr(length, txt, key, &valueLength);
    return value ? std::string(static_cast<const char*>(value), valueLength) : std::string();
}

// One search: a browse, and a resolve and an address lookup per receiver.
// Every call, and every DNS-SD callback, runs on the queue.
class Search
{
   public:
    explicit Search(dispatch_queue_t queue) : m_queue(queue) {}

    // False when DNS-SD refused the browse.
    bool Start()
    {
        const auto error =
            DNSServiceBrowse(&m_browse, 0, kDNSServiceInterfaceIndexAny, kServiceType, nullptr, &OnBrowse, this);
        if (error != kDNSServiceErr_NoError)
        {
            Log::Error(LogCategory::Discovery, "can't browse {} ({})", kServiceType, error);
            m_browse = nullptr;
            return false;
        }
        DNSServiceSetDispatchQueue(m_browse, m_queue);
        return true;
    }

    // Closes every request, so no callback comes after it.
    void Stop()
    {
        if (m_browse)
        {
            DNSServiceRefDeallocate(m_browse);
            m_browse = nullptr;
        }
        for (auto& [key, instance] : m_instances)
        {
            Close(*instance);
        }
        m_instances.clear();
    }

    // The receivers resolved so far. The same one on two interfaces is
    // listed once.
    [[nodiscard]] std::vector<ChromecastDevice> Devices() const
    {
        std::vector<ChromecastDevice> devices;
        std::set<std::string> seen;
        for (const auto& [key, instance] : m_instances)
        {
            if (instance->port == 0 || instance->ipv4.empty() || !seen.insert(Identity(*instance)).second)
            {
                continue;
            }
            devices.push_back(ToDevice(*instance));
        }
        return devices;
    }

   private:
    struct Instance
    {
        Search* search = nullptr;
        std::string name;
        std::uint32_t interfaceIndex = 0;
        std::string friendlyName;
        std::string castId;
        int port = 0;
        std::string ipv4;
        DNSServiceRef resolve = nullptr;
        DNSServiceRef address = nullptr;
    };

    static std::string Identity(const Instance& instance)
    {
        return instance.castId.empty() ? instance.name : instance.castId;
    }

    static ChromecastDevice ToDevice(const Instance& instance)
    {
        return ChromecastDevice{
            .name = instance.friendlyName.empty() ? instance.name : instance.friendlyName,
            .ipAddress = instance.ipv4,
            .port = instance.port,
            .castId = instance.castId,
        };
    }

    static void Close(Instance& instance)
    {
        if (instance.address)
        {
            DNSServiceRefDeallocate(instance.address);
            instance.address = nullptr;
        }
        if (instance.resolve)
        {
            DNSServiceRefDeallocate(instance.resolve);
            instance.resolve = nullptr;
        }
    }

    static void DNSSD_API OnBrowse(DNSServiceRef, DNSServiceFlags flags, std::uint32_t interfaceIndex,
        DNSServiceErrorType error, const char* name, const char* type, const char* domain, void* context)
    {
        if (error != kDNSServiceErr_NoError)
        {
            return;
        }
        auto* self = static_cast<Search*>(context);
        const auto key = std::string(name) + "|" + std::to_string(interfaceIndex);
        if ((flags & kDNSServiceFlagsAdd) != 0)
        {
            self->Add(key, name, interfaceIndex, type, domain);
        }
        else
        {
            self->Remove(key);
        }
    }

    void Add(const std::string& key, const char* name, std::uint32_t interfaceIndex, const char* type,
        const char* domain)
    {
        if (m_instances.contains(key))
        {
            return;
        }
        auto instance = std::make_unique<Instance>();
        instance->search = this;
        instance->name = name;
        instance->interfaceIndex = interfaceIndex;
        if (DNSServiceResolve(&instance->resolve, 0, interfaceIndex, name, type, domain, &OnResolved,
                instance.get()) == kDNSServiceErr_NoError)
        {
            DNSServiceSetDispatchQueue(instance->resolve, m_queue);
        }
        else
        {
            instance->resolve = nullptr;
        }
        m_instances[key] = std::move(instance);
    }

    void Remove(const std::string& key)
    {
        if (const auto found = m_instances.find(key); found != m_instances.end())
        {
            Close(*found->second);
            m_instances.erase(found);
        }
    }

    static void DNSSD_API OnResolved(DNSServiceRef, DNSServiceFlags, std::uint32_t interfaceIndex,
        DNSServiceErrorType error, const char*, const char* host, std::uint16_t port, std::uint16_t txtLength,
        const unsigned char* txt, void* context)
    {
        if (error != kDNSServiceErr_NoError)
        {
            return;
        }
        auto* instance = static_cast<Instance*>(context);
        instance->port = ntohs(port);
        instance->friendlyName = TxtValue(txtLength, txt, "fn");
        instance->castId = TxtValue(txtLength, txt, "id");
        if (!instance->address)
        {
            instance->search->LookUpAddress(*instance, interfaceIndex, host);
        }
    }

    void LookUpAddress(Instance& instance, std::uint32_t interfaceIndex, const char* host)
    {
        if (DNSServiceGetAddrInfo(&instance.address, 0, interfaceIndex, kDNSServiceProtocol_IPv4, host, &OnAddress,
                &instance) == kDNSServiceErr_NoError)
        {
            DNSServiceSetDispatchQueue(instance.address, m_queue);
        }
        else
        {
            instance.address = nullptr;
        }
    }

    static void DNSSD_API OnAddress(DNSServiceRef, DNSServiceFlags flags, std::uint32_t, DNSServiceErrorType error,
        const char*, const sockaddr* address, std::uint32_t, void* context)
    {
        if (error != kDNSServiceErr_NoError || address == nullptr || address->sa_family != AF_INET ||
            (flags & kDNSServiceFlagsAdd) == 0)
        {
            return;
        }
        char text[INET_ADDRSTRLEN] = {};
        const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(address);
        if (inet_ntop(AF_INET, &ipv4->sin_addr, text, sizeof(text)))
        {
            static_cast<Instance*>(context)->ipv4 = text;
        }
    }

    dispatch_queue_t m_queue;
    DNSServiceRef m_browse = nullptr;
    std::map<std::string, std::unique_ptr<Instance>> m_instances;
};

}  // namespace

ChromecastDiscoveryResult BrowseChromecasts(int timeoutMs)
{
    dispatch_queue_t queue = dispatch_queue_create("mango.chromecast.browse", DISPATCH_QUEUE_SERIAL);
    Search search(queue);

    bool started = false;
    RunOnQueue(queue, [&] { started = search.Start(); });

    ChromecastDiscoveryResult result{.devices = {}, .succeeded = started};
    if (started)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
        RunOnQueue(queue,
            [&]
            {
                result.devices = search.Devices();
                search.Stop();
            });
    }

    dispatch_release(queue);
    return result;
}

}  // namespace mango

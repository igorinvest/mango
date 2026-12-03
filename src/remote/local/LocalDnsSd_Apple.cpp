// LocalAnnouncer and LocalBrowser on macOS: the system's DNS-SD
// (mDNSResponder), driven on a serial dispatch queue. A second responder
// next to the system's would fight it over port 5353.

#include <dispatch/dispatch.h>
#include <dns_sd.h>

#include <arpa/inet.h>
#include <netinet/in.h>

#include <map>
#include <mutex>
#include <string>

#include "../../log/Log.hpp"
#include "LocalAnnouncer.hpp"
#include "LocalBrowser.hpp"

namespace mango::remote
{

namespace
{

dispatch_queue_t MakeQueue(const char* label) { return dispatch_queue_create(label, DISPATCH_QUEUE_SERIAL); }

std::string TxtBytes(const std::map<std::string, std::string>& txt)
{
    TXTRecordRef record;
    TXTRecordCreate(&record, 0, nullptr);
    for (const auto& [key, value] : txt)
    {
        TXTRecordSetValue(&record, key.c_str(), static_cast<std::uint8_t>(value.size()), value.data());
    }
    std::string bytes(static_cast<const char*>(TXTRecordGetBytesPtr(&record)), TXTRecordGetLength(&record));
    TXTRecordDeallocate(&record);
    return bytes;
}

std::map<std::string, std::string> ReadTxt(std::uint16_t length, const unsigned char* bytes)
{
    std::map<std::string, std::string> txt;
    const auto count = TXTRecordGetCount(length, bytes);
    for (std::uint16_t i = 0; i < count; ++i)
    {
        char key[256] = {};
        std::uint8_t valueLength = 0;
        const void* value = nullptr;
        if (TXTRecordGetItemAtIndex(length, bytes, i, sizeof(key), key, &valueLength, &value) == kDNSServiceErr_NoError)
        {
            txt[key] = value ? std::string(static_cast<const char*>(value), valueLength) : std::string();
        }
    }
    return txt;
}

// ---- Announcing ---------------------------------------------------------------

class AppleAnnouncer final : public LocalAnnouncer
{
   public:
    AppleAnnouncer() : m_queue(MakeQueue("mango.local.announce")) {}
    ~AppleAnnouncer() override
    {
        Stop();
        dispatch_release(m_queue);
    }

    void Announce(const LocalAnnouncement& announcement) override
    {
        dispatch_sync_f(m_queue, new Task{this, announcement}, [](void* context) {
            std::unique_ptr<Task> task(static_cast<Task*>(context));
            task->self->AnnounceOnQueue(task->announcement);
        });
    }

    void Stop() override
    {
        dispatch_sync_f(m_queue, this, [](void* context) { static_cast<AppleAnnouncer*>(context)->StopOnQueue(); });
    }

   private:
    struct Task
    {
        AppleAnnouncer* self;
        LocalAnnouncement announcement;
    };

    // A changed record only: the same service, its TXT replaced.
    void AnnounceOnQueue(const LocalAnnouncement& announcement)
    {
        const auto txt = TxtBytes(announcement.Txt());
        if (m_ref && m_current && m_current->port == announcement.port &&
            m_current->deviceId == announcement.deviceId)
        {
            DNSServiceUpdateRecord(m_ref, nullptr, 0, static_cast<std::uint16_t>(txt.size()), txt.data(), 0);
            m_current = announcement;
            return;
        }

        StopOnQueue();
        const auto error = DNSServiceRegister(&m_ref, 0, kDNSServiceInterfaceIndexAny,
            announcement.InstanceName().c_str(), LocalAnnouncement::kServiceType, nullptr, nullptr,
            htons(announcement.port), static_cast<std::uint16_t>(txt.size()), txt.data(), &OnRegistered, nullptr);
        if (error != kDNSServiceErr_NoError)
        {
            Log::Warning(LogCategory::Remote, "local: can't announce _mango._tcp ({})", error);
            m_ref = nullptr;
            return;
        }
        DNSServiceSetDispatchQueue(m_ref, m_queue);
        m_current = announcement;
    }

    void StopOnQueue()
    {
        if (m_ref)
        {
            DNSServiceRefDeallocate(m_ref);
            m_ref = nullptr;
        }
        m_current.reset();
    }

    static void DNSSD_API OnRegistered(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType error, const char* name,
        const char*, const char*, void*)
    {
        if (error != kDNSServiceErr_NoError)
        {
            Log::Warning(LogCategory::Remote, "local: announcing failed ({})", error);
            return;
        }
        Log::Info(LogCategory::Remote, "local: announced as {}", name);
    }

    dispatch_queue_t m_queue;
    DNSServiceRef m_ref = nullptr;
    std::optional<LocalAnnouncement> m_current;
};

// ---- Browsing -----------------------------------------------------------------

// Each instance seen: resolved for its port and TXT, then its host for an
// IPv4 address. The resolve stays open, so a TXT change comes in too.
class AppleBrowser final : public LocalBrowser
{
   public:
    AppleBrowser() : m_queue(MakeQueue("mango.local.browse")) {}
    ~AppleBrowser() override
    {
        Stop();
        dispatch_release(m_queue);
    }

    void Start(Handler handler) override
    {
        {
            std::lock_guard lock(m_handlerMutex);
            m_handler = std::move(handler);
        }
        dispatch_sync_f(m_queue, this, [](void* context) { static_cast<AppleBrowser*>(context)->StartOnQueue(); });
    }

    void Stop() override
    {
        {
            std::lock_guard lock(m_handlerMutex);
            m_handler = nullptr;
        }
        dispatch_sync_f(m_queue, this, [](void* context) { static_cast<AppleBrowser*>(context)->StopOnQueue(); });
    }

   private:
    struct Instance
    {
        AppleBrowser* browser = nullptr;
        std::string name;
        std::uint32_t interfaceIndex = 0;
        DNSServiceRef resolve = nullptr;
        DNSServiceRef address = nullptr;
        std::optional<LocalAnnouncement> announced;
        std::string ipv4;
    };

    void StartOnQueue()
    {
        if (m_browse)
        {
            return;
        }
        const auto error = DNSServiceBrowse(&m_browse, 0, kDNSServiceInterfaceIndexAny,
            LocalAnnouncement::kServiceType, nullptr, &OnBrowse, this);
        if (error != kDNSServiceErr_NoError)
        {
            Log::Warning(LogCategory::Remote, "local: can't browse _mango._tcp ({})", error);
            m_browse = nullptr;
            return;
        }
        DNSServiceSetDispatchQueue(m_browse, m_queue);
    }

    void StopOnQueue()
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
        auto* self = static_cast<AppleBrowser*>(context);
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
        instance->browser = this;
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
        const auto found = m_instances.find(key);
        if (found == m_instances.end())
        {
            return;
        }
        Close(*found->second);
        m_instances.erase(found);
        Publish();
    }

    static void DNSSD_API OnResolved(DNSServiceRef, DNSServiceFlags, std::uint32_t interfaceIndex,
        DNSServiceErrorType error, const char*, const char* host, std::uint16_t port, std::uint16_t txtLength,
        const unsigned char* txt, void* context)
    {
        auto* instance = static_cast<Instance*>(context);
        if (error != kDNSServiceErr_NoError)
        {
            return;
        }
        instance->announced = LocalAnnouncement::FromTxt(ReadTxt(txtLength, txt), ntohs(port));
        if (!instance->address)
        {
            if (DNSServiceGetAddrInfo(&instance->address, 0, interfaceIndex, kDNSServiceProtocol_IPv4, host,
                    &OnAddress, instance) == kDNSServiceErr_NoError)
            {
                DNSServiceSetDispatchQueue(instance->address, instance->browser->m_queue);
            }
            else
            {
                instance->address = nullptr;
            }
        }
        instance->browser->Publish();
    }

    static void DNSSD_API OnAddress(DNSServiceRef, DNSServiceFlags flags, std::uint32_t, DNSServiceErrorType error,
        const char*, const sockaddr* address, std::uint32_t, void* context)
    {
        auto* instance = static_cast<Instance*>(context);
        if (error != kDNSServiceErr_NoError || address == nullptr || address->sa_family != AF_INET ||
            (flags & kDNSServiceFlagsAdd) == 0)
        {
            return;
        }
        char text[INET_ADDRSTRLEN] = {};
        const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(address);
        if (inet_ntop(AF_INET, &ipv4->sin_addr, text, sizeof(text)))
        {
            instance->ipv4 = text;
            instance->browser->Publish();
        }
    }

    // One entry per device: the same Mango on two interfaces is listed once.
    void Publish()
    {
        std::map<std::string, NearbyMango> byId;
        for (const auto& [key, instance] : m_instances)
        {
            if (instance->announced && !instance->ipv4.empty())
            {
                byId.try_emplace(instance->announced->deviceId, NearbyMango{*instance->announced, instance->ipv4});
            }
        }
        std::vector<NearbyMango> devices;
        for (auto& [id, device] : byId)
        {
            devices.push_back(std::move(device));
        }

        std::lock_guard lock(m_handlerMutex);
        if (m_handler)
        {
            m_handler(devices);
        }
    }

    dispatch_queue_t m_queue;
    DNSServiceRef m_browse = nullptr;
    std::map<std::string, std::unique_ptr<Instance>> m_instances;

    std::mutex m_handlerMutex;
    Handler m_handler;
};

}  // namespace

std::unique_ptr<LocalAnnouncer> LocalAnnouncer::Create() { return std::make_unique<AppleAnnouncer>(); }

std::unique_ptr<LocalBrowser> LocalBrowser::Create() { return std::make_unique<AppleBrowser>(); }

}  // namespace mango::remote

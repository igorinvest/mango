// LocalAnnouncer and LocalBrowser on Windows: the system's DNS-SD
// (DnsServiceRegister, DnsServiceBrowse, DnsServiceResolve; Windows 10
// 1809 and later). Its callbacks come on the system's thread pool. A
// second responder next to the system's would fight it over port 5353.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../../file/File.hpp"
#include "../../log/Log.hpp"
#include "../../server/NetworkUtils.hpp"
#include "LocalAnnouncer.hpp"
#include "LocalBrowser.hpp"

#pragma comment(lib, "dnsapi.lib")

namespace mango::remote
{

namespace
{

constexpr auto kDomain = L"._mango._tcp.local";

std::wstring Wide(const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())).wstring(); }

std::string Narrow(const wchar_t* text) { return text ? File::ToUtf8(std::filesystem::path(text)) : std::string(); }

std::wstring HostName()
{
    wchar_t name[256] = {};
    DWORD size = static_cast<DWORD>(std::size(name));
    if (!GetComputerNameExW(ComputerNameDnsHostname, name, &size))
    {
        return L"mango.local";
    }
    return std::wstring(name) + L".local";
}

// ---- Announcing ---------------------------------------------------------------

class WindowsAnnouncer final : public LocalAnnouncer
{
   public:
    ~WindowsAnnouncer() override { Stop(); }

    void Announce(const LocalAnnouncement& announcement) override
    {
        std::lock_guard lock(m_mutex);
        DeregisterLocked();

        const auto txt = announcement.Txt();
        std::vector<std::wstring> keys;
        std::vector<std::wstring> values;
        for (const auto& [key, value] : txt)
        {
            keys.push_back(Wide(key));
            values.push_back(Wide(value));
        }
        std::vector<PCWSTR> keyPointers;
        std::vector<PCWSTR> valuePointers;
        for (std::size_t i = 0; i < keys.size(); ++i)
        {
            keyPointers.push_back(keys[i].c_str());
            valuePointers.push_back(values[i].c_str());
        }

        IP4_ADDRESS ip4 = 0;
        const auto lan = NetworkUtils::GetLanIPAddress();
        const bool hasIp = !lan.empty() && inet_pton(AF_INET, lan.c_str(), &ip4) == 1;

        const auto serviceName = Wide(announcement.InstanceName()) + kDomain;
        const auto hostName = HostName();
        m_instance = DnsServiceConstructInstance(serviceName.c_str(), hostName.c_str(), hasIp ? &ip4 : nullptr,
            nullptr, announcement.port, 0, 0, static_cast<DWORD>(keyPointers.size()), keyPointers.data(),
            valuePointers.data());
        if (!m_instance)
        {
            Log::Warning(LogCategory::Remote, "local: can't build the _mango._tcp record");
            return;
        }

        m_request = {};
        m_request.Version = DNS_QUERY_REQUEST_VERSION1;
        m_request.InterfaceIndex = 0;
        m_request.pServiceInstance = m_instance;
        m_request.pRegisterCompletionCallback = &OnRegistered;
        m_request.pQueryContext = nullptr;
        m_request.unicastEnabled = FALSE;
        const auto status = DnsServiceRegister(&m_request, nullptr);
        if (status != DNS_REQUEST_PENDING)
        {
            Log::Warning(LogCategory::Remote, "local: can't announce _mango._tcp ({})", status);
            DnsServiceFreeInstance(m_instance);
            m_instance = nullptr;
            return;
        }
        m_registered = true;
    }

    void Stop() override
    {
        std::lock_guard lock(m_mutex);
        DeregisterLocked();
    }

   private:
    void DeregisterLocked()
    {
        if (m_registered)
        {
            m_request.pRegisterCompletionCallback = &OnDeregistered;
            DnsServiceDeRegister(&m_request, nullptr);
            m_registered = false;
        }
        if (m_instance)
        {
            DnsServiceFreeInstance(m_instance);
            m_instance = nullptr;
        }
    }

    static void WINAPI OnRegistered(DWORD status, PVOID, PDNS_SERVICE_INSTANCE instance)
    {
        if (status == ERROR_SUCCESS)
        {
            Log::Info(LogCategory::Remote, "local: announced _mango._tcp");
        }
        else
        {
            Log::Warning(LogCategory::Remote, "local: announcing failed ({})", status);
        }
        if (instance)
        {
            DnsServiceFreeInstance(instance);
        }
    }

    static void WINAPI OnDeregistered(DWORD, PVOID, PDNS_SERVICE_INSTANCE instance)
    {
        if (instance)
        {
            DnsServiceFreeInstance(instance);
        }
    }

    std::mutex m_mutex;
    PDNS_SERVICE_INSTANCE m_instance = nullptr;
    DNS_SERVICE_REGISTER_REQUEST m_request{};
    bool m_registered = false;
};

// ---- Browsing -----------------------------------------------------------------

// A PTR with TTL 0 is a goodbye. Every other one is resolved (again) for
// its port, TXT and address.
class WindowsBrowser final : public LocalBrowser
{
   public:
    ~WindowsBrowser() override { Stop(); }

    void Start(Handler handler) override
    {
        std::lock_guard lock(m_mutex);
        if (m_browsing)
        {
            return;
        }
        m_handler = std::move(handler);

        DNS_SERVICE_BROWSE_REQUEST request{};
        request.Version = DNS_QUERY_REQUEST_VERSION1;
        request.InterfaceIndex = 0;
        request.QueryName = L"_mango._tcp.local";
        request.pBrowseCallback = &OnBrowse;
        request.pQueryContext = this;
        const auto status = DnsServiceBrowse(&request, &m_cancel);
        if (status != DNS_REQUEST_PENDING)
        {
            Log::Warning(LogCategory::Remote, "local: can't browse _mango._tcp ({})", status);
            return;
        }
        m_browsing = true;
    }

    void Stop() override
    {
        std::map<std::wstring, std::shared_ptr<Resolve>> resolves;
        {
            std::lock_guard lock(m_mutex);
            m_handler = nullptr;
            if (m_browsing)
            {
                DnsServiceBrowseCancel(&m_cancel);
                m_browsing = false;
            }
            resolves = std::exchange(m_resolves, {});
            m_devices.clear();
        }
        for (auto& [name, resolve] : resolves)
        {
            DnsServiceResolveCancel(&resolve->cancel);
        }
    }

   private:
    struct Resolve
    {
        WindowsBrowser* browser = nullptr;
        std::wstring name;
        DNS_SERVICE_CANCEL cancel{};
    };

    // DnsServiceBrowse is wide-only: its records hold wide strings even when
    // PDNS_RECORD is the narrow DNS_RECORDA (no UNICODE in this build).
    static void WINAPI OnBrowse(DWORD status, PVOID context, PDNS_RECORD records)
    {
        auto* self = static_cast<WindowsBrowser*>(context);
        if (status == ERROR_SUCCESS)
        {
            for (auto* record = reinterpret_cast<PDNS_RECORDW>(records); record != nullptr; record = record->pNext)
            {
                if (record->wType == DNS_TYPE_PTR && record->Data.PTR.pNameHost)
                {
                    self->OnInstance(record->Data.PTR.pNameHost, record->dwTtl == 0);
                }
            }
        }
        if (records)
        {
            DnsRecordListFree(records, DnsFreeRecordList);
        }
    }

    void OnInstance(const std::wstring& name, bool gone)
    {
        std::unique_lock lock(m_mutex);
        if (!m_browsing)
        {
            return;
        }
        if (gone)
        {
            m_devices.erase(name);
            PublishLocked(lock);
            return;
        }
        if (m_resolves.contains(name))
        {
            return;
        }

        auto resolve = std::make_shared<Resolve>();
        resolve->browser = this;
        resolve->name = name;
        DNS_SERVICE_RESOLVE_REQUEST request{};
        request.Version = DNS_QUERY_REQUEST_VERSION1;
        request.InterfaceIndex = 0;
        request.QueryName = const_cast<PWSTR>(resolve->name.c_str());
        request.pResolveCompletionCallback = &OnResolved;
        request.pQueryContext = resolve.get();
        if (DnsServiceResolve(&request, &resolve->cancel) == DNS_REQUEST_PENDING)
        {
            m_resolves[name] = std::move(resolve);
        }
    }

    static void WINAPI OnResolved(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance)
    {
        auto* resolve = static_cast<Resolve*>(context);
        resolve->browser->OnResolvedInstance(resolve->name, status == ERROR_SUCCESS ? instance : nullptr);
        if (instance)
        {
            DnsServiceFreeInstance(instance);
        }
    }

    void OnResolvedInstance(const std::wstring& name, PDNS_SERVICE_INSTANCE instance)
    {
        std::unique_lock lock(m_mutex);
        const auto found = m_resolves.find(name);
        if (found == m_resolves.end())
        {
            return;  // Stopped meanwhile.
        }
        const auto keep = found->second;  // Its callback is running: freed after.
        m_resolves.erase(found);

        const auto device = instance ? Read(*instance) : std::nullopt;
        if (device)
        {
            m_devices[name] = *device;
        }
        PublishLocked(lock);
    }

    static std::optional<NearbyMango> Read(const DNS_SERVICE_INSTANCE& instance)
    {
        std::map<std::string, std::string> txt;
        for (DWORD i = 0; i < instance.dwPropertyCount; ++i)
        {
            txt[Narrow(instance.keys[i])] = Narrow(instance.values[i]);
        }
        const auto announced = LocalAnnouncement::FromTxt(txt, instance.wPort);
        if (!announced || !instance.ip4Address)
        {
            return std::nullopt;
        }
        char text[INET_ADDRSTRLEN] = {};
        in_addr address{};
        address.s_addr = *instance.ip4Address;
        if (!inet_ntop(AF_INET, &address, text, sizeof(text)))
        {
            return std::nullopt;
        }
        return NearbyMango{*announced, text};
    }

    // The handler is called without the lock, with a copy of the list.
    void PublishLocked(std::unique_lock<std::mutex>& lock)
    {
        std::map<std::string, NearbyMango> byId;
        for (const auto& [name, device] : m_devices)
        {
            byId.try_emplace(device.announced.deviceId, device);
        }
        std::vector<NearbyMango> devices;
        for (auto& [id, device] : byId)
        {
            devices.push_back(std::move(device));
        }
        const auto handler = m_handler;
        lock.unlock();
        if (handler)
        {
            handler(devices);
        }
    }

    std::mutex m_mutex;
    Handler m_handler;
    bool m_browsing = false;
    DNS_SERVICE_CANCEL m_cancel{};
    std::map<std::wstring, std::shared_ptr<Resolve>> m_resolves;
    std::map<std::wstring, NearbyMango> m_devices;
};

}  // namespace

std::unique_ptr<LocalAnnouncer> LocalAnnouncer::Create() { return std::make_unique<WindowsAnnouncer>(); }

std::unique_ptr<LocalBrowser> LocalBrowser::Create() { return std::make_unique<WindowsBrowser>(); }

}  // namespace mango::remote

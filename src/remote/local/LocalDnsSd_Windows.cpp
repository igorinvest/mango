// LocalAnnouncer and LocalBrowser on Windows: the system's DNS-SD
// (DnsServiceRegister, DnsServiceBrowse, DnsServiceResolve; Windows 10
// 1809 and later). Its callbacks come on the system's thread pool. A
// second responder next to the system's would fight it over port 5353.

// winsock2.h before windows.h, and windows.h before windns.h: each needs
// the one before it.
// clang-format off
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>
// clang-format on

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../file/File.hpp"
#include "../../log/Log.hpp"
#include "LocalAnnouncer.hpp"
#include "LocalBrowser.hpp"
#include "network/NetworkUtils.hpp"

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

class BrowseState;

// Callback contexts handed to DNS-SD as numbers rather than pointers.
// Windows doesn't say whether a cancelled browse or resolve can still call
// back, so a late callback looks its number up here, and finds nothing once
// its browser has stopped.
class CallbackContexts
{
   public:
    static PVOID Add(const std::shared_ptr<BrowseState>& state)
    {
        auto& table = Table();
        const std::lock_guard lock(table.mutex);
        const auto id = table.nextId++;
        table.states[id] = state;
        return reinterpret_cast<PVOID>(id);
    }

    static void Remove(PVOID context)
    {
        auto& table = Table();
        const std::lock_guard lock(table.mutex);
        table.states.erase(reinterpret_cast<std::uintptr_t>(context));
    }

    // nullptr once removed.
    static std::shared_ptr<BrowseState> Find(PVOID context)
    {
        auto& table = Table();
        const std::lock_guard lock(table.mutex);
        const auto found = table.states.find(reinterpret_cast<std::uintptr_t>(context));
        return found != table.states.end() ? found->second.lock() : nullptr;
    }

   private:
    struct Contexts
    {
        std::mutex mutex;
        std::map<std::uintptr_t, std::weak_ptr<BrowseState>> states;
        std::uintptr_t nextId = 1;
    };

    // Never destroyed: a callback may still come while the process exits.
    static Contexts& Table()
    {
        static auto* contexts = new Contexts;
        return *contexts;
    }
};

// What the browser's callbacks reach. They hold it while they run, so it
// outlives a browser destroyed meanwhile.
//
// A PTR with TTL 0 is a goodbye. Every other one is resolved (again) for its
// port, TXT and address. Lock order: m_controlMutex, m_handlerMutex, m_mutex.
class BrowseState : public std::enable_shared_from_this<BrowseState>
{
   public:
    void Start(LocalBrowser::Handler handler)
    {
        const std::lock_guard control(m_controlMutex);
        // Written only under m_controlMutex.
        if (m_browsing)
        {
            return;
        }
        {
            const std::lock_guard lock(m_handlerMutex);
            m_handler = std::move(handler);
        }

        const std::lock_guard lock(m_mutex);
        m_browseContext = CallbackContexts::Add(shared_from_this());
        DNS_SERVICE_BROWSE_REQUEST request{};
        request.Version = DNS_QUERY_REQUEST_VERSION1;
        request.InterfaceIndex = 0;
        request.QueryName = L"_mango._tcp.local";
        request.pBrowseCallback = &OnBrowse;
        request.pQueryContext = m_browseContext;
        const auto status = DnsServiceBrowse(&request, &m_cancel);
        if (status != DNS_REQUEST_PENDING)
        {
            Log::Warning(LogCategory::Remote, "local: can't browse _mango._tcp ({})", status);
            CallbackContexts::Remove(std::exchange(m_browseContext, nullptr));
            return;
        }
        m_browsing = true;
    }

    // No handler call after this returns: it waits for one in progress.
    // So the handler must not call it.
    void Stop()
    {
        const std::lock_guard control(m_controlMutex);
        {
            const std::lock_guard lock(m_handlerMutex);
            m_handler = nullptr;
        }

        bool wasBrowsing = false;
        std::map<PVOID, Resolve> resolves;
        {
            const std::lock_guard lock(m_mutex);
            wasBrowsing = std::exchange(m_browsing, false);
            CallbackContexts::Remove(std::exchange(m_browseContext, nullptr));
            resolves = std::exchange(m_resolves, {});
            for (const auto& [context, resolve] : resolves)
            {
                CallbackContexts::Remove(context);
            }
            m_devices.clear();
        }

        // Without m_mutex: a callback waiting for it can finish meanwhile.
        if (wasBrowsing)
        {
            DnsServiceBrowseCancel(&m_cancel);
        }
        for (auto& [context, resolve] : resolves)
        {
            DnsServiceResolveCancel(&resolve.cancel);
        }
    }

   private:
    struct Resolve
    {
        std::wstring name;
        DNS_SERVICE_CANCEL cancel{};
    };

    // DnsServiceBrowse is wide-only: its records hold wide strings even when
    // PDNS_RECORD is the narrow DNS_RECORDA (no UNICODE in this build).
    static void WINAPI OnBrowse(DWORD status, PVOID context, PDNS_RECORD records)
    {
        if (const auto state = CallbackContexts::Find(context); state && status == ERROR_SUCCESS)
        {
            for (auto* record = reinterpret_cast<PDNS_RECORDW>(records); record != nullptr; record = record->pNext)
            {
                if (record->wType == DNS_TYPE_PTR && record->Data.PTR.pNameHost)
                {
                    state->OnInstance(record->Data.PTR.pNameHost, record->dwTtl == 0);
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
        {
            const std::lock_guard lock(m_mutex);
            if (!m_browsing)
            {
                return;
            }
            if (!gone)
            {
                StartResolveLocked(name);
                return;
            }
            m_devices.erase(name);
        }
        Publish();
    }

    void StartResolveLocked(const std::wstring& name)
    {
        const bool resolving = std::ranges::any_of(
            m_resolves, [&name](const auto& item) { return item.second.name == name; });
        if (resolving)
        {
            return;
        }

        const auto context = CallbackContexts::Add(shared_from_this());
        auto& resolve = m_resolves[context];
        resolve.name = name;
        DNS_SERVICE_RESOLVE_REQUEST request{};
        request.Version = DNS_QUERY_REQUEST_VERSION1;
        request.InterfaceIndex = 0;
        request.QueryName = const_cast<PWSTR>(resolve.name.c_str());
        request.pResolveCompletionCallback = &OnResolved;
        request.pQueryContext = context;
        if (DnsServiceResolve(&request, &resolve.cancel) != DNS_REQUEST_PENDING)
        {
            m_resolves.erase(context);
            CallbackContexts::Remove(context);
        }
    }

    // Comes once per resolve.
    static void WINAPI OnResolved(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance)
    {
        if (const auto state = CallbackContexts::Find(context))
        {
            state->OnResolvedInstance(context, status == ERROR_SUCCESS ? instance : nullptr);
        }
        CallbackContexts::Remove(context);
        if (instance)
        {
            DnsServiceFreeInstance(instance);
        }
    }

    void OnResolvedInstance(PVOID context, PDNS_SERVICE_INSTANCE instance)
    {
        {
            const std::lock_guard lock(m_mutex);
            const auto found = m_resolves.find(context);
            if (found == m_resolves.end())
            {
                return;  // Stopped meanwhile.
            }
            if (const auto device = instance ? Read(*instance) : std::nullopt)
            {
                m_devices[found->second.name] = *device;
            }
            m_resolves.erase(found);
        }
        Publish();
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

    // One entry per device: the same Mango on two interfaces is listed once.
    std::vector<NearbyMango> DevicesLocked() const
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
        return devices;
    }

    // Under m_handlerMutex, so the calls come in order and none starts after
    // Stop. The list is read after taking it: the last call has the latest.
    void Publish()
    {
        const std::lock_guard handlerLock(m_handlerMutex);
        if (!m_handler)
        {
            return;
        }
        std::vector<NearbyMango> devices;
        {
            const std::lock_guard lock(m_mutex);
            devices = DevicesLocked();
        }
        m_handler(devices);
    }

    std::mutex m_controlMutex;

    std::mutex m_handlerMutex;
    LocalBrowser::Handler m_handler;

    std::mutex m_mutex;
    bool m_browsing = false;
    PVOID m_browseContext = nullptr;
    DNS_SERVICE_CANCEL m_cancel{};
    std::map<PVOID, Resolve> m_resolves;
    std::map<std::wstring, NearbyMango> m_devices;
};

class WindowsBrowser final : public LocalBrowser
{
   public:
    ~WindowsBrowser() override { Stop(); }

    void Start(Handler handler) override { m_state->Start(std::move(handler)); }

    void Stop() override { m_state->Stop(); }

   private:
    std::shared_ptr<BrowseState> m_state = std::make_shared<BrowseState>();
};

}  // namespace

std::unique_ptr<LocalAnnouncer> LocalAnnouncer::Create() { return std::make_unique<WindowsAnnouncer>(); }

std::unique_ptr<LocalBrowser> LocalBrowser::Create() { return std::make_unique<WindowsBrowser>(); }

}  // namespace mango::remote

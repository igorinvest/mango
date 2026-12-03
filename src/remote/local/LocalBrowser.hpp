#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "LocalAnnouncement.hpp"

namespace mango::remote
{

// Browses _mango._tcp continuously and keeps the list of Mangos it sees,
// with their IPv4 addresses (see LocalAnnouncer for the platforms). The
// handler gets the whole list after each change, on the browser's own
// thread. This device's own announcement may be in it.
class LocalBrowser
{
   public:
    using Handler = std::function<void(const std::vector<NearbyMango>& devices)>;

    virtual ~LocalBrowser() = default;

    virtual void Start(Handler handler) = 0;

    // No handler call after this returns.
    virtual void Stop() = 0;

    // This platform's.
    [[nodiscard]] static std::unique_ptr<LocalBrowser> Create();
};

}  // namespace mango::remote

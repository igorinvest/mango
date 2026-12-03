#pragma once

#include <memory>

#include "LocalAnnouncement.hpp"

namespace mango::remote
{

// Announces this Mango as _mango._tcp on the local network, with the
// system's own responder where there is one: DNS-SD on macOS and Windows,
// the mdns library on Linux (see the _Apple, _Windows and _Linux files).
// Announce again with a changed record to update it. Any thread.
class LocalAnnouncer
{
   public:
    virtual ~LocalAnnouncer() = default;

    virtual void Announce(const LocalAnnouncement& announcement) = 0;

    // Takes the announcement off the network.
    virtual void Stop() = 0;

    // This platform's.
    [[nodiscard]] static std::unique_ptr<LocalAnnouncer> Create();
};

}  // namespace mango::remote

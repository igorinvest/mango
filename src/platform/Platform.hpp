#pragma once

// The platform this engine was built for, for the code that only names it
// (the device kind other Mangos show, DLNA's Server header). Backed by
// Platform_Apple.cpp, Platform_Linux.cpp and Platform_Windows.cpp, so the
// code that asks needs no #if.
enum class Platform
{
    Mac,
    Iphone,
    AppleTv,
    Windows,
    Linux,
};

Platform ThisPlatform();

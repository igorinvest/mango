#include "Platform.hpp"

#include <TargetConditionals.h>

Platform ThisPlatform()
{
#if TARGET_OS_TV
    return Platform::AppleTv;
#elif TARGET_OS_IOS
    return Platform::Iphone;
#else
    return Platform::Mac;
#endif
}

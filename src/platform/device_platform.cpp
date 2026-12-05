// The platform this binary is built for: CMake's RETROGC_PLATFORM (mister or recalbox).

#include "platform.h"

std::unique_ptr<Platform> make_device_platform()
{
#if defined(RETROGC_PLATFORM_RECALBOX)
    return make_recalbox_platform();
#else
    return make_mister_platform();
#endif
}

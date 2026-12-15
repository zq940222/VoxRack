#include "VoxRackVersion.h"

#ifndef VOXRACK_VERSION_STRING
#define VOXRACK_VERSION_STRING "0.1.1"
#endif

namespace voxrack {

const char* getAppVersion() noexcept
{
    return VOXRACK_VERSION_STRING;
}

} // namespace voxrack

#include "VoxRackVersion.h"

#ifndef VOXRACK_VERSION_STRING
#define VOXRACK_VERSION_STRING "3.5.1"
#endif

namespace voxrack {

const char* getAppVersion() noexcept
{
    return VOXRACK_VERSION_STRING;
}

} // namespace voxrack

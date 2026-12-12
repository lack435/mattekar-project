#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace AcCore
{
	// The initial, credential-free Logon datagram. A status check never answers the challenge.
	AC_CORE_API std::vector<uint8_t> MakeServerStatusProbe();
	AC_CORE_API bool IsServerStatusReply(const uint8_t* Data, size_t Size);
}

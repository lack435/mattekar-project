#pragma once

#include "CoreTypes.h"
#include "Internationalization/Text.h"

enum class EAcNativeSessionError : uint8;

namespace AcLobbyNativeStatus
{
FText DescribeError(EAcNativeSessionError Error);
}

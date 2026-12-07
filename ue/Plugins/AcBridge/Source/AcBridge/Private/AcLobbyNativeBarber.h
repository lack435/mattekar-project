#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct AcBarberRequest;
struct FAcNativeBarberState;

/**
 * The native session's barber, read and driven through the lobby while a native character is in world. Outside that
 * gate each call is false; RequestBarber also needs the session still in the world entry the request's bridge_epoch
 * named, and leaves OutSequence 0 when it sends nothing.
 */
namespace AcLobbyNativeBarber
{
	bool CopyBarber(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeBarberState& Out);
	bool RequestBarber(UAcLobbyDomain& Lobby, const AcBarberRequest& Request, uint32& OutSequence);
}

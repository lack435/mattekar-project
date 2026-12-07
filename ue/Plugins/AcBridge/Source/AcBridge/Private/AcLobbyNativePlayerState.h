#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct FAcNativePlayerState;
struct FAcNativePlayerStateCommand;

/**
 * The native session's player state (character options, spell favorites, item shortcuts and the like), read and
 * changed through the lobby while a native character is in world. Outside that gate each call is false;
 * RequestPlayerState is true only when the session queued the command.
 */
namespace AcLobbyNativePlayerState
{
	bool CopyPlayerState(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativePlayerState& Out);
	bool RequestPlayerState(UAcLobbyDomain& Lobby, const FAcNativePlayerStateCommand& Command);
}

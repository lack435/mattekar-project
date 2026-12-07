#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct FAcNativeSocialCommand;
struct FAcNativeSocialSnapshot;
enum class EAcNativeGameplayResult : uint8;

/**
 * The native session's social state, read and driven through the lobby while a native character is
 * in world. CopySocial is false outside that gate; RequestSocial is Unavailable there or once the
 * session left the world entry that Epoch named.
 */
namespace AcLobbyNativeSocial
{
	bool CopySocial(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeSocialSnapshot& Out);
	EAcNativeGameplayResult RequestSocial(UAcLobbyDomain& Lobby, const FAcNativeSocialCommand& Command, uint32 Epoch);
}

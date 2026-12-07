#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct AcMiniGameRequest;
struct AcMiniGameSession;
enum class EAcNativeGameplayResult : uint8;

/**
 * The native session's chess game, read and driven through the lobby while a native character is in world. Outside
 * that gate CopyChess is false and RequestChess Unavailable; RequestChess also needs the session still in the world
 * entry the request's bridge_epoch named.
 */
namespace AcLobbyNativeMiniGame
{
	bool CopyChess(const UAcLobbyDomain& Lobby, uint32& InOutRevision, AcMiniGameSession& Out);
	EAcNativeGameplayResult RequestChess(UAcLobbyDomain& Lobby, const AcMiniGameRequest& Request);
}

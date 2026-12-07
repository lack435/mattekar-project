#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

class UAcLobbyDomain;
struct FAcNativeComponentDefinition;
struct FAcNativeSpellbook;

/** The native session's spellbook and spell components, read through the lobby while a native character is in world;
 * outside that gate each call is false. */
namespace AcLobbyNativeMagic
{
	bool CopySpellbook(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeSpellbook& Out);
	bool CopyComponents(const UAcLobbyDomain& Lobby, TArray<FAcNativeComponentDefinition>& Out);
}

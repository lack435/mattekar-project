#pragma once

#include "HAL/Platform.h"

class FString;
class UAcLobbyDomain;
struct AcCraftingOperationResult;
struct FAcNativeCraftingPrompt;
struct FAcNativeSalvageCommand;
struct FAcNativeSalvagePanel;
enum class EAcNativeGameplayResult : uint8;

/**
 * The native session's salvage panel and crafting prompt, read and driven through the lobby while a
 * native character is in world. Outside that gate each call is false, empty, Unavailable or does
 * nothing; RequestSalvage also needs the session still in the world entry that Epoch named.
 */
namespace AcLobbyNativeCrafting
{
	FAcNativeSalvagePanel CopySalvagePanel(const UAcLobbyDomain& Lobby);
	bool EditSalvage(UAcLobbyDomain& Lobby, uint32 Generation, uint32 ItemId, bool bStage, bool bPreviewOnly,
		FString& OutReason);
	void CloseSalvage(UAcLobbyDomain& Lobby, uint32 Generation);
	EAcNativeGameplayResult RequestSalvage(UAcLobbyDomain& Lobby, const FAcNativeSalvageCommand& Command, uint32 Epoch);
	bool TakeSalvageResult(UAcLobbyDomain& Lobby, AcCraftingOperationResult& Out);
	bool CopyCraftingPrompt(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeCraftingPrompt& Out);
}

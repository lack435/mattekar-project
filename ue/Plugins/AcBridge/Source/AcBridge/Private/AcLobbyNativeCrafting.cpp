#include "AcLobbyNativeCrafting.h"

#include "AcLobbyDomain.h"
#include "AcNativeCraftingState.h"
#include "AcNativeSession.h"

namespace AcLobbyNativeCrafting
{
	FAcNativeSalvagePanel CopySalvagePanel(const UAcLobbyDomain& Lobby)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session ? Session->CopySalvagePanel() : FAcNativeSalvagePanel{};
	}

	bool EditSalvage(UAcLobbyDomain& Lobby, uint32 Generation, uint32 ItemId, bool bStage, bool bPreviewOnly,
		FString& OutReason)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->EditSalvage(Generation, ItemId, bStage, bPreviewOnly, OutReason);
	}

	void CloseSalvage(UAcLobbyDomain& Lobby, uint32 Generation)
	{
		if (FAcNativeSession* Session = Lobby.FindNativeInWorldSession())
		{
			Session->CloseSalvage(Generation);
		}
	}

	EAcNativeGameplayResult RequestSalvage(UAcLobbyDomain& Lobby, const FAcNativeSalvageCommand& Command, uint32 Epoch)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session ? Session->RequestSalvage(Command) : EAcNativeGameplayResult::Unavailable;
	}

	bool TakeSalvageResult(UAcLobbyDomain& Lobby, AcCraftingOperationResult& Out)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->TakeSalvageResult(Out);
	}

	bool CopyCraftingPrompt(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeCraftingPrompt& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyCraftingPrompt(InOutRevision, Out);
	}
}

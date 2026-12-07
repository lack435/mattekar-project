#include "AcCraftingDomain.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeCrafting.h"
#include "AcNativeCraftingState.h"

UAcLobbyDomain* UAcCraftingDomain::GetNativeLobby() const
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
}

void UAcCraftingDomain::SyncNativeStaging(const FAcNativeSalvagePanel& Panel)
{
	StagedIids.Reset();
	if (Panel.Generation != DismissedSessionGeneration)
	{
		for (uint32 Id : Panel.StagedItems)
		{
			StagedIids.Add(Id);
		}
	}
}

void UAcCraftingDomain::TickNative(UAcLobbyDomain& Lobby, const FAcFrameContextV2& Context)
{
	const FAcNativeSalvagePanel Panel = AcLobbyNativeCrafting::CopySalvagePanel(Lobby);
	if (Context.bInWorld && Panel.Generation &&
		(Panel.Generation != PresentedSessionGeneration || Model->IsSessionOpen() !=
			(Panel.ToolId != 0 && Panel.Generation != DismissedSessionGeneration)))
	{
		FAcCraftingSessionState Session;
		Session.bOpen = Panel.ToolId != 0;
		Session.bStagingOnly = false;
		Session.BridgeEpoch = Context.BridgeEpoch;
		Session.PlayerEpoch = Context.BridgeEpoch;
		Session.PlayerIid = Context.PlayerGuid;
		Session.ToolIid = Panel.ToolId;
		Session.SessionGeneration = Panel.Generation;
		ApplySession(Session);
	}
	if (StagedIids.Num() != Panel.StagedItems.Num() && Panel.Generation != DismissedSessionGeneration)
	{
		SyncNativeStaging(Panel);
		PublishStaging(Model->GetStatusMessage(), StatusTone);
	}
	AcCraftingOperationResult NativeResult{};
	if (AcLobbyNativeCrafting::TakeSalvageResult(Lobby, NativeResult))
	{
		FAcCraftingOperationResultState Result;
		Result.RequestId = (static_cast<uint64>(NativeResult.request_id_hi) << 32) | NativeResult.request_id_lo;
		Result.SubmittedBridgeEpoch = Context.BridgeEpoch;
		Result.SubmittedPlayerEpoch = Context.BridgeEpoch;
		Result.TerminalState = NativeResult.terminal_state;
		Result.ErrorCode = NativeResult.error_code;
		Result.Flags = NativeResult.flags;
		Result.SkillUsed = NativeResult.skill_used;
		Result.AugmentationBonus = NativeResult.augmentation_bonus;
		// The worker counts messages, while the inventory model counts published
		// packs. Inspect any pack that was published after the submit baseline.
		Result.UnsuitableIids.Append(NativeResult.unsuitable_iids, NativeResult.unsuitable_count);
		Result.Materials.Append(NativeResult.materials, NativeResult.material_count);
		ApplyOperationResult(Result);
	}
	TryFinishReconciliation();
	EnsureWidget();
}

// UAcLobbyDomain's reads and requests on the native session: thin forwards to the in-world FAcNativeSession, gated
// on the lobby holding one (and, where an epoch is passed, on that epoch's world entry still being current).
#include "AcLobbyDomain.h"
#include "AcLobbyNativeSession.h"

#include "AcCore/AcClientRuleProfile.h"
#include "AcNativeBookSnapshot.h"
#include "AcNativeCharacterData.h"
#include "AcNativeCharacterLook.h"
#include "AcNativeContracts.h"
#include "AcNativeInscription.h"
#include "AcNativeObjectAppearance.h"
#include "AcNativeUiEvent.h"
#include "AcWorldNameQuery.h"
#include "ac_bridge_protocol.h"

const FAcNativeSessionUpdate* UAcLobbyDomain::GetNativeUpdate() const
{
	return Native && Native->Session && (Phase == EAcLobbyPhase::Ready || Phase == EAcLobbyPhase::NativeInWorld)
		? &Native->Update : nullptr;
}

const FString* UAcLobbyDomain::FindNativeSessionDatDirectory() const
{
	return Native && Native->Session ? &Native->Session->GetDatDirectory() : nullptr;
}

const AcCore::FClientRuleProfile& UAcLobbyDomain::GetNativeClientRules() const
{
	return Native && Native->Session ? Native->Session->GetClientRules() : AcCore::RetailClientRules;
}

uint32 UAcLobbyDomain::GetNativeSessionEpoch() const
{
	return GetNativeUpdate() ? Native->SessionEpoch : 0;
}

bool UAcLobbyDomain::RequestNativeCharacterCreation(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::Ready &&
		Native->Session->RequestCreateCharacter(Choice, OutRequestId);
}

bool UAcLobbyDomain::RequestNativeCharacterDeletion(uint32 CharacterId, const FString& ConfirmedName,
	uint64 ExpectedRevision, uint32& OutRequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::Ready &&
		Native->Session->RequestDeleteCharacter(CharacterId, ConfirmedName, ExpectedRevision, OutRequestId);
}

bool UAcLobbyDomain::RequestNativeCharacterRestore(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::Ready &&
		Native->Session->RequestRestoreCharacter(CharacterId, ExpectedRevision, OutRequestId);
}

FString UAcLobbyDomain::GetNativeDecalEndpoint() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		&& (Native->bManualDecalHost || (State.bLoadDecal && Native->DecalHost.IsRunning() && !Native->DecalHost.IsStopping()))
		? Native->Session->GetDecalEndpoint() : FString();
}

const FAcNativeDecalSidecar* UAcLobbyDomain::GetNativeDecalHost(bool& bOutManual) const
{
	bOutManual = Native && Native->bManualDecalHost;
	return Native ? &Native->DecalHost : nullptr;
}

uint32 UAcLobbyDomain::CopyNativeWorldFrame(AcBridgeFrame& Out, uint16& OutTeleportStamp,
	AcNameplateFrame* OutNameplates, FAcNativeOriginalViewFrame* OutOriginalView, AcTranslucencyFrame* OutTranslucency,
	AcAttachmentFrame* OutAttachments, AcAnimationPartFrame* OutParts, uint32* OutSoundSequence) const
{
	if (!Native || !Native->Session || Phase != EAcLobbyPhase::NativeInWorld ||
		!Native->Session->CopyWorldFrame(Native->Update.WorldEntrySequence, Out, OutTeleportStamp, OutNameplates,
			OutOriginalView, OutTranslucency, OutAttachments, OutParts, OutSoundSequence))
	{
		return 0;
	}
	Out.particles.render_policy = AcNativeRenderDegrades::ApplyOriginalViewMode(
		Native->RenderDegrades.GetPolicy(Subsystem), OutOriginalView);
	return Native->SessionEpoch;
}

void UAcLobbyDomain::ObserveNativeFramePublished(uint32 Epoch) const
{
	if (Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch))
	{
		Native->Session->ObservePublishedFrame(Epoch);
	}
}

uint32 UAcLobbyDomain::CopyNativeTeleport(FAcNativeTeleportState& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyTeleport(Native->Update.WorldEntrySequence, Out) ? Native->SessionEpoch : 0;
}

bool UAcLobbyDomain::RequestNativeTeleportReady(uint32 Epoch, uint32 Sequence, uint32 DestinationCell)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) &&
		Native->Session->RequestTeleportReady(Native->Update.WorldEntrySequence, Sequence, DestinationCell);
}

bool UAcLobbyDomain::RequestNativeLogoffCovered(uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) &&
		Native->Session->RequestLogoffCovered(Native->Update.WorldEntrySequence);
}

bool UAcLobbyDomain::CopyNativeVitals(AcVitals& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopyVitals(Out);
}

bool UAcLobbyDomain::CopyNativeCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyCharacter(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyInventory(InOutRevision, Out);
}

bool UAcLobbyDomain::ReadNativeCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out,
	FAcNativeSpellFavorites& OutFavorites) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		return Native->Session->CopyCombatBar(InOutRevision, OutMode, Out, OutFavorites);
	}
	if (!InOutRevision)
	{
		return false;
	}
	InOutRevision = 0;
	OutMode = 0;
	Out = {};
	return true;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeCombat(const FAcNativeCombatInput& Input)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestCombat(Input) : EAcNativeGameplayResult::Unavailable;
}

bool UAcLobbyDomain::ReadNativeCombatSnapshot(uint32 PlayerId, FAcNativeCombatSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyCombatSnapshot(PlayerId, Out);
}

bool UAcLobbyDomain::CopyNativeCasts(FAcNativeCastSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopyCasts(Out);
}

uint32 UAcLobbyDomain::ReadNativePhysicalAttackBindingMode() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->ReadPhysicalAttackBindingMode() : 0u;
}

uint32 UAcLobbyDomain::ReadNativeRequestedCombatMode() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->ReadRequestedCombatMode() : 0u;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeMovementAction(EAcNativeMovementAction Action)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestMovementAction(Action) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeSelectionKey(uint32 RetailAction)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestSelectionKey(RetailAction) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeFocusAction(EAcNativeFocusAction Action, uint32 AimSourceId,
	bool bHelpsOthers, bool bToGive, TArray<uint32> BehindWall, TOptional<TArray<uint32>> InSight, bool bTakesCaster, uint32 ShownUseId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestFocusAction(
			Action, AimSourceId, bHelpsOthers, bToGive, MoveTemp(BehindWall), MoveTemp(InSight), bTakesCaster, ShownUseId)
		: EAcNativeGameplayResult::Unavailable;
}

void UAcLobbyDomain::AskNativeUseHint(TArray<uint32> BehindWall, uint32 ShownId)
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->AskUseHint(MoveTemp(BehindWall), ShownId);
	}
}

bool UAcLobbyDomain::CopyNativeUseHint(uint32& InOutRevision, FAcNativeUseHint& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyUseHint(InOutRevision, Out);
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeAnimationEmote(uint32 Command)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestAnimationEmote(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeSpellCast(uint32 SpellId, uint32 TargetId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestSpellCast(SpellId, TargetId) : EAcNativeGameplayResult::Unavailable;
}

void UAcLobbyDomain::SetNativeGamepadMagic(bool bKeepsNextCast, bool bAutoTargets)
{
	if (Native && Native->Session)
	{
		Native->Session->SetGamepadMagic(bKeepsNextCast, bAutoTargets);
	}
}

bool UAcLobbyDomain::FindNativeHelpfulSpellAim(uint32 SpellId, uint32& OutTarget, TArray<uint32>& OutChoices) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->FindHelpfulSpellAim(SpellId, OutTarget, OutChoices);
}

bool UAcLobbyDomain::CopyNativeBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyBook(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeAppraisals(uint32& InOutRevision, TArray<FAcNativeAppraisalRef>& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyAppraisals(InOutRevision, Out);
}

bool UAcLobbyDomain::RequestNativeInscription(uint32 Epoch, FAcNativeInscriptionCommand Command, uint32& OutSequence)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->HasWorldEpoch(Epoch) && Native->Session->RequestInscription(MoveTemp(Command), OutSequence);
}

bool UAcLobbyDomain::CopyNativeInscriptionResult(FAcNativeInscriptionResult& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyInscriptionResult(Out);
}

bool UAcLobbyDomain::RequestNativeBook(uint32 Epoch, FAcNativeBookCommand Command, uint32& OutRequest)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->HasWorldEpoch(Epoch) && Native->Session->RequestBook(MoveTemp(Command), OutRequest);
}

const FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession() const
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld ? Native->Session.Get() : nullptr;
}

FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession()
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld ? Native->Session.Get() : nullptr;
}

const FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession(uint32 Epoch) const
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) ?
		Native->Session.Get() : nullptr;
}

FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession(uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) ?
		Native->Session.Get() : nullptr;
}

bool UAcLobbyDomain::CopyNativeVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyVendor(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeVendorStage(uint32 Epoch, FAcNativeVendorStageView& InOut) const
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) &&
		Native->Session->CopyVendorStage(InOut);
}

uint64 UAcLobbyDomain::EditNativeVendorStage(uint32 Epoch, const FAcNativeVendorStageEdit& Edit)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->EditVendorStage(Edit) : 0;
}

bool UAcLobbyDomain::CopyNativeExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyExternalContainer(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeTrade(uint32& InOutRevision, AcTradeSession& Out, TArray<AcInventoryNode>& OutSelfItems,
	TArray<AcInventoryNode>& OutPartnerItems, uint32& OutCompletionCount) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyTrade(InOutRevision, Out, OutSelfItems, OutPartnerItems, OutCompletionCount);
}

bool UAcLobbyDomain::IsNativeOtherPlayer(uint32 ObjectId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->IsOtherPlayer(ObjectId);
}

bool UAcLobbyDomain::PlanNativeWorldDrop(uint32 ItemId, uint32 TargetId, uint32 Quantity,
	AcCore::FWorldDropDecision& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->PlanWorldDrop(ItemId, TargetId, Quantity, Out);
}

uint32 UAcLobbyDomain::QueryNativeUseTarget(uint32 SourceId, uint32 TargetId) const
{
	const std::optional<bool> bCompatible = Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->IsUseTargetCompatible(SourceId, TargetId) : std::nullopt;
	if (!bCompatible)
	{
		return AC_TARGET_QUERY_UNAVAILABLE;
	}
	return *bCompatible ? AC_TARGET_QUERY_COMPATIBLE : AC_TARGET_QUERY_INCOMPATIBLE;
}

bool UAcLobbyDomain::IsNativeAimTarget(uint32 SourceId, uint32 TargetId, bool bAllowCarried) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->IsAimTarget(SourceId, TargetId, bAllowCarried);
}

bool UAcLobbyDomain::IsNativeGiveTarget(uint32 TargetId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->IsGiveTarget(TargetId);
}

bool UAcLobbyDomain::CanNativeBeOfferedItems(uint32 TargetId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CanBeOfferedItems(TargetId);
}

uint32 UAcLobbyDomain::GetNativePlayerObjectId() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld ? Native->Session->GetPlayerObjectId() : 0u;
}

bool UAcLobbyDomain::IsNativePlaced(uint32 ObjectId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->IsPlaced(ObjectId);
}

EAcNativeGameplayResult UAcLobbyDomain::AnswerNativeConfirmation(const FAcNativeConfirmationAnswer& Answer, uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->AnswerConfirmation(Answer) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeVendor(const FAcNativeVendorCommand& Command, uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->RequestVendor(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeTrade(const FAcNativeTradeCommand& Command, uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->RequestTrade(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestInventory(Intent, RequestId) : EAcNativeGameplayResult::Unavailable;
}

bool UAcLobbyDomain::TakeNativeInventoryResult(FAcNativeInventoryResult& Out)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->TakeInventoryResult(Out);
}

EAcNativeOpenContainerCheck UAcLobbyDomain::CheckNativeOpenContainer(uint32 ObjectId, FString& OutReason) const
{
	if (!Native || !Native->Session || Phase != EAcLobbyPhase::NativeInWorld)
	{
		OutReason = TEXT("Not in the world.");
		return EAcNativeOpenContainerCheck::Gone;
	}
	return Native->Session->CheckOpenContainer(ObjectId, OutReason);
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeAppraise(uint32 ObjectId, bool bBackground, bool bHoldAdminTarget,
	bool bHover)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestAppraise(ObjectId, bBackground, bHoldAdminTarget, bHover) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeModAppraise(uint32 ObjectId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestModAppraise(ObjectId) : EAcNativeGameplayResult::Unavailable;
}

bool UAcLobbyDomain::IsNativeObjectKnown(uint32 ObjectId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->IsObjectKnown(ObjectId);
}

TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe> UAcLobbyDomain::FindNativeAppraisal(uint32 ObjectId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->FindAppraisal(ObjectId) : nullptr;
}

bool UAcLobbyDomain::HasNativeAppraisalSpacing() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->GetClientRules().AppraisalInterval > 0.0;
}

EAcNativeAppraisalDispatch UAcLobbyDomain::GetNativeAppraisalDispatch(uint32 ObjectId, double AfterSeconds,
	double& OutSentAtSeconds) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->GetAppraisalDispatch(ObjectId, AfterSeconds, OutSentAtSeconds)
		: EAcNativeAppraisalDispatch::None;
}

void UAcLobbyDomain::SetNativeSelection(uint32 ObjectId)
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->SetSelection(ObjectId);
	}
}

void UAcLobbyDomain::ObserveNativeSelectionView(uint32 Epoch, EAcNativeSelectionViewEvent Event,
	TFunctionRef<bool(uint32)> WasDrawn) const
{
	if (Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch))
	{
		Native->Session->ObserveSelectionView(Native->Update.WorldEntrySequence, Event, WasDrawn);
	}
}

void UAcLobbyDomain::SetNativeViewer(uint16 TeleportStamp, uint32 ViewGeneration,
	const FAcNativeViewerControls* Controls, uint64 RequestFrame) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->SetViewer(Native->Update.WorldEntrySequence, TeleportStamp, ViewGeneration, Controls, RequestFrame);
	}
}

bool UAcLobbyDomain::QueryNativeWorldName(uint32 Iid, FAcWorldNameAckState& Out) const
{
	FAcNativeWorldName Answer{};
	if (!(Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->QueryWorldName(Iid, Answer)))
	{
		return false;
	}
	Out = FAcWorldNameAckState();
	Out.Iid = Iid;
	Out.Result = Answer.Name.IsEmpty() ? AC_WORLD_NAME_UNKNOWN : AC_WORLD_NAME_NAMED;
	Out.Name = MoveTemp(Answer.Name);
	Out.ItemType = Answer.ItemType;
	Out.Wcid = Answer.Wcid;
	Out.StackSize = Answer.StackSize;
	Out.MaxStackSize = Answer.MaxStackSize;
	Out.IconDid = Answer.IconId;
	Out.UnderlayIconDid = Answer.UnderlayIconId;
	Out.OverlayIconDid = Answer.OverlayIconId;
	Out.WeenieBitfield = Answer.DescriptionFlags;
	return true;
}

bool UAcLobbyDomain::CopyNativeObjectAppearance(uint32 Iid, FAcNativeObjectAppearance& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyObjectAppearance(Iid, Out);
}

bool UAcLobbyDomain::CopyNativeCharacterLook(FAcNativeCharacterLook& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopyCharacterLook(Out);
}

bool UAcLobbyDomain::ComposeNativeCharacterLook(const FAcNativeCharacterLook& Look, FAcNativeCharacterAppearance& Out) const
{
	return Native && Native->Session && Native->Session->ComposeCharacterLook(Look, Out);
}

bool UAcLobbyDomain::CopyNativeSelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopySelectionIndicator(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyLinkStatus(InOutRevision, Out);
}

bool UAcLobbyDomain::ReadNativeSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName,
	AcSelectionUse& OutUse, bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana,
	uint32& OutCastFlags) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		return Native->Session->ReadSelection(InOutRevision, OutObjectId, OutName, OutUse,
			bOutHealthValid, OutHealthFraction, OutMana, OutCastFlags);
	}
	if (InOutRevision)
	{
		InOutRevision = 0;
		OutObjectId = 0;
		OutName.Reset();
		OutUse = {};
		bOutHealthValid = false;
		OutHealthFraction = 0.0f;
		OutMana = {};
		OutCastFlags = 0;
		return true;
	}
	return false;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeChatCommand(const FString& Command, uint32 RecipientId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestChatCommand(Command, RecipientId) : EAcNativeGameplayResult::Unavailable;
}

double UAcLobbyDomain::GetLastNativePlayerCommandSeconds() const
{
	return Native && Native->Session ? Native->Session->GetLastPlayerCommandSeconds() : 0.0;
}

double UAcLobbyDomain::GetLastNativeAdminTargetSeconds() const
{
	return Native && Native->Session ? Native->Session->GetLastAdminTargetSeconds() : 0.0;
}

TOptional<bool> UAcLobbyDomain::GetNativeRoomChatEligibility(EAcNativeChatRoom Room) const
{
	if (Phase != EAcLobbyPhase::NativeInWorld)
	{
		return {};
	}
	return Native && Native->Session && Native->Session->CanSendRoomChat(Room);
}

bool UAcLobbyDomain::RequestNativeChatLinkClick(uint32 Id, const FString& Text)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		&& Native->Session->RequestChatLinkClick(Id, Text);
}

bool UAcLobbyDomain::RequestNativeChatCoordinateClick(double NorthSouth, double EastWest)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		&& Native->Session->RequestChatCoordinateClick(NorthSouth, EastWest);
}

FAcNativeGameplayStatus UAcLobbyDomain::GetNativeGameplayStatus() const
{
	return Native && Native->Session ? Native->Session->GetGameplayStatus() : FAcNativeGameplayStatus{};
}

void UAcLobbyDomain::SetNativeMovementInput(const FAcNativeMovementInput& Input)
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->SetMovementInput(Input);
	}
}

bool UAcLobbyDomain::CopyNativeScriptEvents(AcScriptEvents& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopyScriptEvents(Out);
}

bool UAcLobbyDomain::ReadNativeParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out,
	uint32& OutDropped) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->ReadParticleEvents(ThroughSequence, InOutSequence, Out, OutDropped);
}

bool UAcLobbyDomain::CopyNativeScriptTypeEvents(AcScriptTypeEvents& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyScriptTypeEvents(Out);
}

bool UAcLobbyDomain::CopyNativeSoundEvents(AcSoundEvents& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopySoundEvents(Out);
}

void UAcLobbyDomain::SetNativeOriginalViewSoundListener(uint32 Epoch, const AcCore::FObjectPosition& Listener)
{
	if (Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch))
	{
		Native->Session->SetOriginalViewSoundListener(Listener);
	}
}

TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> UAcLobbyDomain::GetNativePresentationAudit() const
{
	return Native && Native->Session ? Native->Session->GetPresentationAudit() : nullptr;
}

void UAcLobbyDomain::ReadNativeUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out,
	uint32& OutDropped) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->ReadUiEvents(InOutLastSeq, Out, OutDropped);
	}
	else
	{
		InOutLastSeq = ~0u;
		OutDropped = 0;
	}
}

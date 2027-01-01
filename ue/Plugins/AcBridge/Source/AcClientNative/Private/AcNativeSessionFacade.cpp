#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

bool FAcNativeSession::Poll(FAcNativeSessionUpdate& InOutUpdate) const
{
	return Worker->Poll(InOutUpdate);
}

bool FAcNativeSession::IsCurrentWorldEntry(uint64 WorldEntrySequence) const
{
	return Worker->IsCurrentWorldEntry(WorldEntrySequence);
}

bool FAcNativeSession::CopyWorldFrame(uint64 WorldEntrySequence, AcBridgeFrame& Out, uint16& OutTeleportStamp,
	AcNameplateFrame* OutNameplates, FAcNativeOriginalViewFrame* OutOriginalView, AcTranslucencyFrame* OutTranslucency,
	AcAttachmentFrame* OutAttachments, AcAnimationPartFrame* OutParts, uint32* OutSoundSequence) const
{
	return Worker->CopyWorldFrame(WorldEntrySequence, Out, OutTeleportStamp, OutNameplates, OutOriginalView,
		OutTranslucency, OutAttachments, OutParts, OutSoundSequence);
}

bool FAcNativeSession::CopyInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const
{
	return Worker && Worker->CopyInventory(InOutRevision, Out);
}

bool FAcNativeSession::CopyCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out,
	FAcNativeSpellFavorites& OutFavorites) const
{
	return Worker && Worker->CopyCombatBar(InOutRevision, OutMode, Out, OutFavorites);
}

bool FAcNativeSession::CopyCombatSnapshot(uint32 PlayerId, FAcNativeCombatSnapshot& Out) const
{
	return Worker && Worker->CopyCombatSnapshot(PlayerId, Out);
}

bool FAcNativeSession::CopyCasts(FAcNativeCastSnapshot& Out) const
{
	if (!Worker)
	{
		return false;
	}
	Worker->GetNextCast().GetLog().Copy(FPlatformTime::Seconds(), Out);
	return true;
}

bool FAcNativeSession::CopySpellbook(uint32& InOutRevision, FAcNativeSpellbook& Out) const
{
	return Worker && Worker->CopySpellbook(InOutRevision, Out);
}

bool FAcNativeSession::FindSpellDefinition(uint32 SpellId, AcCore::FSpellBase& Out) const
{
	return Worker && Worker->FindSpellDefinition(SpellId, Out);
}

EAcNativeGameplayResult FAcNativeSession::RequestSpellCast(uint32 SpellId, uint32 TargetId)
{
	return Worker ? Worker->RequestSpellCast(SpellId, TargetId) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSession::FindHelpfulSpellAim(uint32 SpellId, uint32& OutTarget, TArray<uint32>& OutChoices) const
{
	return Worker && Worker->FindHelpfulSpellAim(SpellId, OutTarget, OutChoices);
}

EAcNativeGameplayResult FAcNativeSession::RequestMovementAction(EAcNativeMovementAction Action)
{
	return Worker ? Worker->RequestMovementAction(Action) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult FAcNativeSession::RequestAnimationEmote(uint32 Command)
{
	return Worker ? Worker->RequestAnimationEmote(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult FAcNativeSession::RequestCombat(const FAcNativeCombatInput& Input)
{
	return Worker ? Worker->RequestCombat(Input) : EAcNativeGameplayResult::Unavailable;
}

uint32 FAcNativeSession::ReadPhysicalAttackBindingMode() const
{
	return Worker ? Worker->ReadPhysicalAttackBindingMode() : 0u;
}

uint32 FAcNativeSession::ReadRequestedCombatMode() const
{
	return Worker ? Worker->ReadRequestedCombatMode() : 0u;
}

EAcNativeGameplayResult FAcNativeSession::RequestInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId)
{
	return Worker ? Worker->RequestInventory(Intent, RequestId) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSession::TakeInventoryResult(FAcNativeInventoryResult& Out)
{
	return Worker && Worker->TakeInventoryResult(Out);
}

EAcNativeOpenContainerCheck FAcNativeSession::CheckOpenContainer(uint32 ObjectId, FString& OutReason) const
{
	if (!Worker)
	{
		OutReason = TEXT("Not in the world.");
		return EAcNativeOpenContainerCheck::Gone;
	}
	return Worker->CheckOpenContainer(ObjectId, OutReason);
}

void FAcNativeSession::SetSelection(uint32 ObjectId)
{
	if (Worker)
	{
		Worker->SetSelection(ObjectId);
	}
}

void FAcNativeSession::ObserveSelectionView(uint64 WorldEntrySequence, EAcNativeSelectionViewEvent Event,
	TFunctionRef<bool(uint32)> WasDrawn)
{
	if (Worker)
	{
		Worker->ObserveSelectionView(WorldEntrySequence, Event, WasDrawn);
	}
}

EAcNativeGameplayResult FAcNativeSession::RequestSelectionKey(uint32 RetailAction)
{
	return Worker ? Worker->RequestSelectionKey(RetailAction) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult FAcNativeSession::RequestFocusAction(EAcNativeFocusAction Action, uint32 AimSourceId,
	bool bHelpsOthers, bool bToGive, TArray<uint32> BehindWall, TOptional<TArray<uint32>> InSight, bool bTakesCaster, uint32 ShownUseId)
{
	return Worker ? Worker->RequestFocusAction(
			Action, AimSourceId, bHelpsOthers, bToGive, MoveTemp(BehindWall), MoveTemp(InSight), bTakesCaster, ShownUseId)
		: EAcNativeGameplayResult::Unavailable;
}

void FAcNativeSession::AskUseHint(TArray<uint32> BehindWall, uint32 ShownId)
{
	if (Worker)
	{
		Worker->AskUseHint(MoveTemp(BehindWall), ShownId);
	}
}

bool FAcNativeSession::CopyUseHint(uint32& InOutRevision, FAcNativeUseHint& Out) const
{
	return Worker && Worker->CopyUseHint(InOutRevision, Out);
}

bool FAcNativeSession::ReadSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName,
	AcSelectionUse& OutUse, bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana,
	uint32& OutCastFlags) const
{
	return Worker && Worker->ReadSelection(InOutRevision, OutObjectId, OutName, OutUse,
		bOutHealthValid, OutHealthFraction, OutMana, OutCastFlags);
}

FString FAcNativeSession::GetDecalEndpoint() const
{
	return Worker ? Worker->GetDecalEndpoint() : FString();
}

void FAcNativeSession::SetDecalHostActive(bool bActive)
{
	if (Worker)
	{
		Worker->SetDecalHostActive(bActive);
	}
}

void FAcNativeSession::SetRynthLinkConnect(bool bConnect)
{
	if (Worker)
	{
		// -MattekarRynthLink keeps it on, as it does at login.
		Worker->SetRynthLinkConnect(bConnect || FParse::Param(FCommandLine::Get(), TEXT("MattekarRynthLink")));
	}
}

void FAcNativeSession::SetCreatureSeparation(uint8 Mode, const AcCore::FCreatureSeparationTuning& Tuning)
{
	if (Worker)
	{
		Worker->SetCreatureSeparation(Mode, Tuning);
	}
}

void FAcNativeSession::SetArrivalSlideScale(float Scale)
{
	if (Worker)
	{
		Worker->SetArrivalSlideScale(Scale);
	}
}

void FAcNativeSession::SetCompassRadarRange(float Meters)
{
	if (Worker)
	{
		Worker->SetCompassRadarRange(Meters);
	}
}

uint32 FAcNativeSession::GetAdminFogColor() const
{
	return Worker ? Worker->GetAdminFogColor() : 0u;
}

void FAcNativeSession::RequestNearby()
{
	if (Worker)
	{
		Worker->RequestNearby();
	}
}

bool FAcNativeSession::CopyNearby(uint32& InOutSerial, TArray<FAcNativeNearbyObject>& Out) const
{
	return Worker && Worker->CopyNearby(InOutSerial, Out);
}

void FAcNativeSession::SetAutoTargetOptions(bool bEarly, bool bNearestMelee, bool bClosestMissile)
{
	if (Worker)
	{
		Worker->SetAutoTargetOptions(bEarly, bNearestMelee, bClosestMissile);
	}
}

void FAcNativeSession::SetGamepadMagic(bool bKeepsNextCast, bool bAutoTargets)
{
	if (Worker)
	{
		Worker->GetNextCast().SetOptions(bKeepsNextCast, bAutoTargets);
	}
}

bool FAcNativeSession::RequestChatLinkClick(uint32 Id, const FString& Text)
{
	return Worker->RequestChatLinkClick(Id, Text);
}

bool FAcNativeSession::RequestChatCoordinateClick(double NorthSouth, double EastWest)
{
	return Worker && Worker->RequestChatCoordinateClick(NorthSouth, EastWest);
}

EAcNativeGameplayResult FAcNativeSession::RequestChatCommand(const FString& Command, uint32 RecipientId)
{
	return Worker->RequestChatCommand(Command, RecipientId);
}

void FAcNativeSession::SetMovementInput(const FAcNativeMovementInput& Input)
{
	Worker->SetMovementInput(Input);
}

bool FAcNativeSession::IsAutorunning() const
{
	return Worker->IsPlayerAutorunning();
}

FAcNativeGameplayStatus FAcNativeSession::GetGameplayStatus() const
{
	return Worker->GetGameplayStatus();
}

bool FAcNativeSession::CopyScriptEvents(AcScriptEvents& Out) const
{
	if (Worker)
	{
		Worker->CopyScriptEvents(Out);
	}
	return Worker.IsValid();
}

TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> FAcNativeSession::GetPresentationAudit() const
{
	return Worker ? Worker->GetPresentationAudit() : nullptr;
}

bool FAcNativeSession::ReadParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out,
	uint32& OutDropped) const
{
	if (Worker)
	{
		Worker->ReadParticleEvents(ThroughSequence, InOutSequence, Out, OutDropped);
	}
	return Worker.IsValid();
}

bool FAcNativeSession::CopyScriptTypeEvents(AcScriptTypeEvents& Out) const
{
	if (Worker)
	{
		Worker->CopyScriptTypeEvents(Out);
	}
	return Worker.IsValid();
}

bool FAcNativeSession::CopySoundEvents(AcSoundEvents& Out) const
{
	if (Worker)
	{
		Worker->CopySoundEvents(Out);
	}
	return Worker.IsValid();
}

void FAcNativeSession::ReadUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out,
	uint32& OutDropped) const
{
	Worker->ReadUiEvents(InOutLastSeq, Out, OutDropped);
}

bool FAcNativeSession::RequestEnter(uint32 CharacterId)
{
	return Worker->RequestEnter(CharacterId);
}

bool FAcNativeSession::RequestCreateCharacter(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId)
{
	return Worker->RequestCreateCharacter(Choice, OutRequestId);
}

bool FAcNativeSession::RequestDeleteCharacter(uint32 CharacterId, const FString& ConfirmedName,
	uint64 ExpectedRevision, uint32& OutRequestId)
{
	return Worker->RequestDeleteCharacter(CharacterId, ConfirmedName, ExpectedRevision, OutRequestId);
}

bool FAcNativeSession::RequestCharacterLogoff()
{
	return Worker->RequestCharacterLogoff();
}

void FAcNativeSession::RequestClose()
{
	Worker->Stop();
}

void FAcNativeSession::RequestQuitClose()
{
	Worker->RequestQuitClose();
}

bool FAcNativeSession::IsFinished() const
{
	return !Worker || Worker->IsFinished();
}

bool FAcNativeSession::RequestRestoreCharacter(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId)
{
	return Worker->RequestRestoreCharacter(CharacterId, ExpectedRevision, OutRequestId);
}

#pragma once

#include "AcNativeRynthUi.h"
#include "AcNativeSessionTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

#include <optional>

namespace AcCore
{
	struct FCreatureSeparationTuning;
	struct FClientRuleProfile;
}

/** One login attempt. The game thread submits commands and polls snapshots. */
class ACCLIENTNATIVE_API FAcNativeSession final
{
public:
	/**
	 * Takes the password for this one attempt and clears the caller's string. bDecalEndpoint opens the
	 * local endpoint a Decal plugin host attaches to (where Decal is installed, so a Load Decal ticked at
	 * character select can still start one; -MattekarNativeDecal forces it). Plugins see chat and prompts
	 * first only while SetDecalHostActive says a host runs.
	 */
	static TUniquePtr<FAcNativeSession> Start(const FString& Host, uint16 Port, const FString& Account,
		FString& Password, const FString& DatDirectory, bool bDecalEndpoint, const FString& OverlaySourceKey = {});
	~FAcNativeSession();

	bool Poll(FAcNativeSessionUpdate& InOutUpdate) const;
	const FString& GetDatDirectory() const;
	const AcCore::FClientRuleProfile& GetClientRules() const;
	bool IsCurrentWorldEntry(uint64 WorldEntrySequence) const;
	void SetViewer(uint64 WorldEntrySequence, uint16 TeleportStamp, uint32 ViewGeneration,
		const FAcNativeViewerControls* Controls, uint64 RequestFrame);
	/** Copy the placed-object view and paired presentation data for the observed world entry. */
	bool CopyWorldFrame(uint64 WorldEntrySequence, AcBridgeFrame& Out, uint16& OutTeleportStamp,
		AcNameplateFrame* OutNameplates = nullptr, FAcNativeOriginalViewFrame* OutOriginalView = nullptr,
		AcTranslucencyFrame* OutTranslucency = nullptr,
		struct AcAttachmentFrame* OutAttachments = nullptr, AcAnimationPartFrame* OutParts = nullptr,
		uint32* OutSoundSequence = nullptr) const;
	void ObservePublishedFrame(uint32 Epoch);
	bool CopyTeleport(uint64 WorldEntrySequence, FAcNativeTeleportState& Out) const;
	bool RequestTeleportReady(uint64 WorldEntrySequence, uint32 Sequence, uint32 DestinationCell);
	bool RequestLogoffCovered(uint64 WorldEntrySequence);
	bool CopyVitals(AcVitals& Out) const;
	bool CopyCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const;
	/** #5403: the player's contract trackers, each row's receipt on the synchronised game clock; false when unchanged. */
	bool CopyContracts(uint32& InOutRevision, FAcNativeContracts& Out) const;
	/** #5403: retail's Contracts tab Abandon (CM_Social::Event_AbandonContract, 0x0316), with no confirmation. */
	EAcNativeGameplayResult RequestAbandonContract(uint32 ContractId);
	bool CopyTitles(uint32& InOutRevision, FAcNativeTitleSnapshot& Out) const;
	bool RequestTitle(uint32 PlayerId, uint32 Revision, uint32 TitleId);
	bool RequestCharacterAdvance(const FAcNativeCharacterAdvanceRequest& Request, uint32& OutSequence);
	bool CopyCharacterAdvanceResult(uint32& InOutSequence, FAcNativeCharacterAdvanceResult& Out) const;
	bool CopyInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const;
	bool CopyCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out, FAcNativeSpellFavorites& OutFavorites) const;
	bool CopyCombatSnapshot(uint32 PlayerId, FAcNativeCombatSnapshot& Out) const;
	bool CopyComponents(TArray<FAcNativeComponentDefinition>& Out) const;
	bool CopyPlayerState(uint32& InOutRevision, FAcNativePlayerState& Out) const;
	EAcNativeGameplayResult RequestPlayerState(const FAcNativePlayerStateCommand& Command);
	bool CopySpellbook(uint32& InOutRevision, FAcNativeSpellbook& Out) const;
	bool CopyBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const;
	bool RequestBook(FAcNativeBookCommand Command, uint32& OutRequest);
	bool CopyAppraisals(uint32& InOutRevision, TArray<FAcNativeAppraisalRef>& Out) const;
	bool RequestInscription(FAcNativeInscriptionCommand Command, uint32& OutSequence);
	bool CopyInscriptionResult(FAcNativeInscriptionResult& Out) const;
	bool CopyHousingProfile(uint32& InOutRevision, FAcNativeHousingProfile& Out) const;
	bool CopyHousingState(uint32& InOutRevision, FAcNativeHousingState& Out) const;
	bool CopyHousingAccess(uint32& InOutRevision, FAcNativeHousingAccess& Out) const;
	void DismissHousing(uint32 MarkerId);
	bool RequestHousingPayment(const FAcNativeHousingPayment& Payment);
	bool RequestHousingManagement(const FAcNativeHousingManagement& Request);
	bool TakeHousingResult(uint64 RequestId, FAcNativeHousingResult& Out);
	bool CopyVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const;
	bool CopyVendorStage(FAcNativeVendorStageView& InOut) const;
	// The revision at acceptance, or zero when refused.
	uint64 EditVendorStage(const FAcNativeVendorStageEdit& Edit);
	bool CopyExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const;
	bool CopyTrade(uint32& InOutRevision, AcTradeSession& Out, uint32& OutCompletionCount) const;
	bool CopyChess(uint32& InOutRevision, AcMiniGameSession& Out) const;
	bool CopyBarber(uint32& InOutRevision, FAcNativeBarberState& Out) const;
	bool RequestBarber(const AcBarberRequest& Request, uint32& OutSequence);
	EAcNativeGameplayResult RequestChess(AcMiniGameRequest Request);
	bool CopyServerDialogs(uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out) const;
	bool AnswerServerDialog(uint32 Serial, bool bAccepted);
	FAcNativeSalvagePanel CopySalvagePanel() const;
	bool EditSalvage(uint32 Generation, uint32 ItemId, bool bStage, bool bPreview, FString& OutReason);
	void CloseSalvage(uint32 Generation);
	EAcNativeGameplayResult RequestSalvage(const FAcNativeSalvageCommand& Command);
	bool TakeSalvageResult(AcCraftingOperationResult& Out);
	bool CopyCraftingPrompt(uint32& InOutRevision, FAcNativeCraftingPrompt& Out) const;
	/** #7113: whether the source in target mode takes TargetId, by retail's quiet check; unset when it cannot be asked. */
	std::optional<bool> IsUseTargetCompatible(uint32 SourceId, uint32 TargetId) const;
	EAcNativeGameplayResult AnswerConfirmation(const FAcNativeConfirmationAnswer& Answer);
	bool CopySocial(uint32& InOutRevision, FAcNativeSocialSnapshot& Out) const;
	EAcNativeGameplayResult RequestSocial(const FAcNativeSocialCommand& Command);
	bool IsOtherPlayer(uint32 ObjectId) const;
	EAcNativeGameplayResult RequestVendor(const FAcNativeVendorCommand& Command);
	EAcNativeGameplayResult RequestTrade(const FAcNativeTradeCommand& Command);
	EAcNativeGameplayResult RequestSpellCast(uint32 SpellId);
	EAcNativeGameplayResult RequestCombat(const FAcNativeCombatInput& Input);
	uint32 ReadPhysicalAttackBindingMode() const;
	/** #7432: the stance a change is on its way to (retail's combat-mode value), 0 while none is pending. */
	uint32 ReadRequestedCombatMode() const;
	EAcNativeGameplayResult RequestMovementAction(EAcNativeMovementAction Action);
	EAcNativeGameplayResult RequestAnimationEmote(uint32 Command);
	EAcNativeGameplayResult RequestInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId = 0);
	bool TakeInventoryResult(FAcNativeInventoryResult& Out);
	EAcNativeGameplayResult RequestAppraise(uint32 ObjectId, bool bBackground = false);
	double GetLastPlayerCommandSeconds() const;
	/** When an admin command last used, or a foreground appraisal last picked, the server's last-appraised object. */
	double GetLastAdminTargetSeconds() const;
	void SetSelection(uint32 ObjectId);
	void ObserveSelectionView(uint64 WorldEntrySequence, EAcNativeSelectionViewEvent Event,
		TFunctionRef<bool(uint32)> WasDrawn);
	/** #5765: retail's keyboard selection keys (Closest, Next and Previous Monster, ...), by retail input action. */
	EAcNativeGameplayResult RequestSelectionKey(uint32 RetailAction);
	bool ReadSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName, AcSelectionUse& OutUse,
		bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana, uint32& OutCastFlags) const;
	/** The object's name and weenie facts as retail's world-name query returns them; false when unknown. */
	bool QueryWorldName(uint32 ObjectId, FAcNativeWorldName& Out) const;
	/** The Vivid Targeting Indicator's inputs, as the bridge's AcSelectionIndicator (#5672). */
	bool CopySelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const;
	/** The ADR 0039 link sample from the native transport while in world, as the bridge's AcLinkStatusSnapshot (#5677). */
	bool CopyLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const;
	/** Rynth's panels (RynthLink's "ui"): whether a Rynth that accepted the hello is connected. */
	bool IsRynthUiReady() const;
	/** What changed in Rynth's panels since InOutRevision: the textures since the last take, and the latest frame. */
	bool TakeRynthUi(uint32& InOutRevision, FAcNativeRynthUi& Out);
	/** UI_VIEW: sent when it changes, and again to a Rynth that connects. */
	void SetRynthUiView(const FAcNativeRynthUiView& View);
	/** UI_INPUT events (AcCore::RynthLink::AppendUi*), sent in order with the next pump; dropped while not ready. */
	void SendRynthUiInput(const std::vector<uint8_t>& Events);
	/** The local Decal endpoint while a session started with bDecalEndpoint runs, else empty. */
	FString GetDecalEndpoint() const;
	/**
	 * #5934: whether a plugin host runs for the endpoint. While none does, typed lines and server prompts go
	 * straight on rather than wait for plugins to see them first. -MattekarNativeDecal keeps it on.
	 */
	void SetDecalHostActive(bool bActive);
	/**
	 * #7283: how remote creatures treat each other (AcCore::ERemoteCreatureSeparation as a byte; 0 is retail), and the
	 * soft variants' ease (ac.Crowd.Separation.*).
	 */
	void SetCreatureSeparation(uint8 Mode, const AcCore::FCreatureSeparationTuning& Tuning);
	/**
	 * ADR 0060 Firm Melee Stops (#7283): the share of its ground motion the local player keeps for a moment after a
	 * server move-to stops it on arrival (1 keeps retail's slide past the target and back, 0 stops it dead).
	 * ac.Crowd.Melee.ArrivalSlide, when set to 0..1, overrides it.
	 */
	void SetArrivalSlideScale(float Scale);
	EAcNativeGameplayResult RequestChatCommand(const FString& Command);
	bool CanSendRoomChat(EAcNativeChatRoom Room) const;
	/** A click on a chat link a Decal plugin wrote, for the plugins; false without a Decal sidecar. */
	bool RequestChatLinkClick(uint32 Id, const FString& Text);
	void SetMovementInput(const FAcNativeMovementInput& Input);
	FAcNativeGameplayStatus GetGameplayStatus() const;
	/** Copy new session text using the same cursor convention as the retail UI event reader. */
	void ReadUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out, uint32& OutDropped) const;
	/** #5818: the server's PlayScriptId / PlayScriptType events as the bridge's script rings carry them. */
	bool CopyScriptEvents(AcScriptEvents& Out) const;
	TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> GetPresentationAudit() const;
	bool ReadParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out, uint32& OutDropped) const;
	bool CopyScriptTypeEvents(AcScriptTypeEvents& Out) const;
	/** #5819: the server's SoundEvents, as the bridge's sound ring carries each play the client admitted. */
	bool CopySoundEvents(AcSoundEvents& Out) const;
	/** Supplies the current camera for retail-style placement. A zero cell clears it. */
	void SetOriginalViewSoundListener(const AcCore::FObjectPosition& Listener);
	bool RequestEnter(uint32 CharacterId);
	bool RequestCreateCharacter(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId);
	bool RequestDeleteCharacter(uint32 CharacterId, const FString& ConfirmedName, uint64 ExpectedRevision, uint32& OutRequestId);
	bool RequestRestoreCharacter(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId);
	bool RequestCharacterLogoff();
	void RequestClose();
	/** True once the worker thread's Run() loop has finished (joining the thread will not block). */
	bool IsFinished() const;

private:
	FAcNativeSession();
	TUniquePtr<FAcNativeSessionWorker> Worker;
};

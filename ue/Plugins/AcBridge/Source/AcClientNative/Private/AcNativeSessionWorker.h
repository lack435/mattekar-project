#pragma once

#include "AcNativeParticleEvents.h"
#include "AcNativePresentationAudit.h"

#include "AcNativeAllegianceTitles.h"
#include "AcNativeAppearance.h"
#include "AcNativeApproachRange.h"
#include "AcNativeCreatureDeath.h"
#include "AcNativeBarberState.h"
#include "AcNativeBook.h"
#include "AcNativeCharacterData.h"
#include "AcNativeCamera.h"
#include "AcNativeContracts.h"
#include "AcNativeFellowshipChat.h"
#include "AcCore/AcCharacterAdvancement.h"
#include "AcNativeChatRooms.h"
#include "AcNativeCombat.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcNativeCommerce.h"
#include "AcNativeExternalContainer.h"
#include "AcNativeGameplay.h"
#include "AcNativeHousing.h"
#include "AcNativeLinkStatus.h"
#include "AcNativeRynthDrive.h"
#include "AcNativeRynthUi.h"
#include "AcNativeSelectionQueries.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcNativeServerDialogSnapshot.h"
#include "AcNativeSessionTypes.h"
#include "AcNativeStartupDiagnostics.h"
#include "AcNativeTeleportHold.h"
#include "AcNativeUiEvent.h"
#include "AcNativeWorldFrame.h"

#include "Containers/StringConv.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Math/Quat.h"
#include "Math/RandomStream.h"
#include "SocketSubsystem.h"

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcChessGame.h"
#include "AcCore/AcCrafting.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcDatRegionLighting.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcRynthLink.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcSmartBoxFrame.h"
#include "AcCore/AcSpellDat.h"
#include "AcCore/AcTransportConnection.h"
#include "ac_decal_action_channel.h"
#include "ac_weather_presentation.h"

#include <atomic>
#include <initializer_list>
#include <string>
#include <vector>

DECLARE_LOG_CATEGORY_EXTERN(LogAcNativeSession, Log, All);

class FAcNativeActionPipe;
class FAcNativeDecalChannel;
class FAcNativeRynthLink;
struct FAcRynthLinkAction;

// Tests reach the worker's private state through a specialization of this template, keyed
// by a tag or the test class, so a new test does not edit this header.
template <typename TagType>
struct TAcNativeSessionWorkerTestAccess;

class FAcNativeSessionWorker final : public FRunnable
{
public:
	FAcNativeSessionWorker(ISocketSubsystem& InSockets, const FString& InHost, uint16 InPort,
		const FString& InAccount, FString& InOutPassword, const FString& InDatDirectory, bool bInDecalEndpoint = false,
		const FString& InOverlaySourceKey = {});
	~FAcNativeSessionWorker() override;
	bool Start();
	uint32 Run() override;
	void Stop() override;
	bool IsFinished() const { return bFinished.load(); }
	const FString& GetDatDirectory() const { return DatDirectory; }
	const AcCore::FClientRuleProfile& GetClientRules() const { return ClientRules; }
	bool RequestCharacterLogoff();
	bool RequestEnter(uint32 CharacterId);
	bool RequestCreateCharacter(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId);
	bool RequestDeleteCharacter(uint32 CharacterId, const FString& ConfirmedName, uint64 ExpectedRevision, uint32& OutRequestId);
	bool RequestRestoreCharacter(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId);
	bool Poll(FAcNativeSessionUpdate& InOutUpdate) const;
	bool IsCurrentWorldEntry(uint64 WorldEntrySequence) const;
	void SetViewer(uint64 WorldEntrySequence, uint16 TeleportStamp, uint32 ViewGeneration,
		const FAcNativeViewerControls* Controls, uint64 RequestFrame);
	bool CopyWorldFrame(uint64 WorldEntrySequence, AcBridgeFrame& Out, uint16& OutTeleportStamp,
		AcNameplateFrame* OutNameplates = nullptr, FAcNativeOriginalViewFrame* OutOriginalView = nullptr,
		AcTranslucencyFrame* OutTranslucency = nullptr,
		struct AcAttachmentFrame* OutAttachments = nullptr, AcAnimationPartFrame* OutParts = nullptr,
		uint32* OutSoundSequence = nullptr) const;
	void ObservePublishedFrame(uint32 Epoch) { Startup.ObservePublishedFrame(Epoch); }
	bool CopyTeleport(uint64 WorldEntrySequence, FAcNativeTeleportState& Out) const;
	bool RequestTeleportReady(uint64 WorldEntrySequence, uint32 Sequence, uint32 DestinationCell);
	bool RequestLogoffCovered(uint64 WorldEntrySequence);
	bool CopyVitals(AcVitals& Out) const;
	bool CopyCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const;
	bool CopyTitles(uint32& InOutRevision, FAcNativeTitleSnapshot& Out) const;
	bool RequestTitle(uint32 ExpectedPlayer, uint32 Revision, uint32 TitleId);
	bool RequestCharacterAdvance(const FAcNativeCharacterAdvanceRequest& Request, uint32& OutSequence);
	bool CopyCharacterAdvanceResult(uint32& InOutSequence, FAcNativeCharacterAdvanceResult& Out) const;
	bool CopyInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const;
	bool CopyExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const;
	bool CopyCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out, FAcNativeSpellFavorites& OutFavorites) const;
	bool CopyCombatSnapshot(uint32 ExpectedPlayer, FAcNativeCombatSnapshot& Out) const;
	EAcNativeGameplayResult RequestCombat(const FAcNativeCombatInput& Input);
	uint32 ReadPhysicalAttackBindingMode() const;
	// #7432: the stance a change is on its way to (retail's combat-mode value), 0 while none is pending.
	uint32 ReadRequestedCombatMode() const;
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
	EAcNativeGameplayResult RequestSpellCast(uint32 SpellId);
	bool CopyVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const;
	bool CopyVendorStage(FAcNativeVendorStageView& InOut);
	uint64 EditVendorStage(const FAcNativeVendorStageEdit& Edit);
	bool CopyTrade(uint32& InOutRevision, AcTradeSession& Out, uint32& OutCompletionCount) const;
	bool CopyChess(uint32& InOutRevision, AcMiniGameSession& Out) const;
	bool CopyBarber(uint32& InOutRevision, FAcNativeBarberState& Out) const;
	bool RequestBarber(AcBarberRequest Request, uint32& OutSequence);
	EAcNativeGameplayResult RequestChess(AcMiniGameRequest Request);
	bool CopyServerDialogs(uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out) const;
	bool AnswerServerDialog(uint32 Serial, bool bAccepted);
	FAcNativeSalvagePanel CopySalvagePanel() const;
	bool EditSalvage(uint32 Generation, uint32 ItemId, bool bStage, bool bPreview, FString& OutReason);
	void CloseSalvage(uint32 Generation);
	EAcNativeGameplayResult RequestSalvage(const FAcNativeSalvageCommand& Command);
	bool TakeSalvageResult(AcCraftingOperationResult& Out);
	bool CopyCraftingPrompt(uint32& InOutRevision, FAcNativeCraftingPrompt& Out) const;
	std::optional<bool> IsUseTargetCompatible(uint32 SourceId, uint32 TargetId) const;
	EAcNativeGameplayResult AnswerConfirmation(const FAcNativeConfirmationAnswer& Answer);
	bool CopySocial(uint32& InOutRevision, FAcNativeSocialSnapshot& Out) const;
	EAcNativeGameplayResult RequestSocial(const FAcNativeSocialCommand& Command);
	bool IsOtherPlayer(uint32 ObjectId) const;
	EAcNativeGameplayResult RequestVendor(const FAcNativeVendorCommand& Command);
	EAcNativeGameplayResult RequestTrade(const FAcNativeTradeCommand& Command);
	EAcNativeGameplayResult RequestInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId);
	bool TakeInventoryResult(FAcNativeInventoryResult& Out);
	EAcNativeGameplayResult RequestAppraise(uint32 ObjectId, bool bBackground = false);
	double GetLastPlayerCommandSeconds() const;
	double GetLastAdminTargetSeconds() const;
	bool CopyContracts(uint32& InOutRevision, FAcNativeContracts& Out) const;
	EAcNativeGameplayResult RequestAbandonContract(uint32 ContractId);
	void SetSelection(uint32 ObjectId);
	void ObserveSelectionView(uint64 WorldEntrySequence, EAcNativeSelectionViewEvent Event,
		TFunctionRef<bool(uint32)> WasDrawn);
	EAcNativeGameplayResult RequestSelectionKey(uint32 RetailAction);
	bool ReadSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName, AcSelectionUse& OutUse,
		bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana, uint32& OutCastFlags) const;
	bool QueryWorldName(uint32 ObjectId, FAcNativeWorldName& Out) const;
	// The Vivid Targeting Indicator's inputs (#5672), when they changed since InOutRevision.
	bool CopySelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const;
	// The ADR 0039 link sample (#5677) while in world, when it changed since InOutRevision.
	bool CopyLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const;
	// Rynth's panels (AcNativeSessionRynth.cpp); any thread.
	bool IsRynthUiReady() const;
	bool TakeRynthUi(uint32& InOutRevision, FAcNativeRynthUi& Out);
	void SetRynthUiView(const FAcNativeRynthUiView& View);
	void SendRynthUiInput(const std::vector<uint8_t>& Events);
	FString GetDecalEndpoint() const;
	void SetDecalHostActive(bool bActive) { bDecalHostActive.store(bActive); }
	// Before Start: connect to a RynthHost the player runs (re/wire/native-rynthlink.md).
	void SetRynthLinkEnabled(bool bEnabled) { bRynthLinkEnabled = bEnabled; }
	void SetCreatureSeparation(uint8 Mode, const AcCore::FCreatureSeparationTuning& Tuning)
	{
		CreatureSeparation.store(Mode);
		SeparationGain.store(Tuning.Gain);
		SeparationMaxSpeed.store(Tuning.MaxSpeed);
		SeparationTolerance.store(Tuning.Tolerance);
	}
	void SetArrivalSlideScale(float Scale) { ArrivalSlideScale.store(Scale); }
	EAcNativeGameplayResult RequestChatCommand(const FString& Command);
	bool CanSendRoomChat(EAcNativeChatRoom Room) const;
	bool RequestChatLinkClick(uint32 Id, const FString& Text);
	FAcNativeGameplayStatus GetGameplayStatus() const;
	void SetMovementInput(const FAcNativeMovementInput& Input);
	EAcNativeGameplayResult RequestMovementAction(EAcNativeMovementAction Action);
	EAcNativeGameplayResult RequestAnimationEmote(uint32 Command);
	void ReadUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out, uint32& OutDropped) const;
	void CopyScriptEvents(AcScriptEvents& Out) const;
	TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> GetPresentationAudit() const { return PresentationAudit; }
	void ReadParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out, uint32& OutDropped) const;
	void CopyScriptTypeEvents(AcScriptTypeEvents& Out) const;
	void CopySoundEvents(AcSoundEvents& Out) const;
	void SetOriginalViewSoundListener(const AcCore::FObjectPosition& Listener);

private:
	template <typename TagType>
	friend struct TAcNativeSessionWorkerTestAccess;
	bool ObserveAccountNotice(const uint8* Data, size_t Size);
	bool BuildAuth(const FTCHARToUTF8& AccountUtf8, AcCore::FTransportLogon& OutAuth);
	void Finish(EAcNativeSessionError InError);
	void Publish(EAcNativeSessionPhase InPhase);
	void ResetCharacterLocked();
	static std::vector<uint8_t> Words(std::initializer_list<uint32> Values);
	void Apply(AcCore::FTransportStep Step);
	bool Send(uint16 Queue, std::vector<uint8_t> Bytes);
	bool SendGameAction(uint32 Sequence, std::vector<uint8_t> Bytes);
	bool SendAppraise(uint32 ObjectId);
	bool SendAbandonContract(uint32 ContractId);
	void ObserveContractsLocked(const AcCore::FInboundMessage& Message, double Now);
	void ObserveAppraisal(AcCore::FInboundMessage& Message);
	void SendInscription(const FAcNativeInscriptionCommand& Command);
	void ClearInscriptionLocked();
	bool UseChessBoard(uint32 ObjectId);
	void SendChess(const AcMiniGameRequest& Request);
	void ObserveChess(const uint8* Data, size_t Size);
	/** One of gmMiniGameUI's chat lines (its SetInfoText): chat type 0 in the chat window. */
	void PostChessLine(const FString& Text);
	void PublishChess();
	void ObserveBarber(const uint8* Data, size_t Size);
	void ApplyBarberRequest(const AcBarberRequest& Request);
	bool BuildBarberLook(const AcCore::FBarberLook& Look);
	void PublishBarber();
	void OpenSalvage(uint32 ObjectId);
	void StageDecalSalvageItem(uint32 ItemId);
	void SubmitDecalSalvage();
	AcDecal::EResult HandleDecalVendorSell(const AcDecal::FRequest& Request, double Now);
	AcDecal::EResult SendDecalTradeAdd(const AcDecal::FRequest& Request);
	AcDecal::EResult SendDecalTradeOperation(const AcDecal::FRequest& Request);
	AcDecal::EResult SendDecalFellowship(const AcDecal::FRequest& Request);
	AcDecal::EResult SendDecalExperience(const AcDecal::FRequest& Request);
	AcDecal::EResult HandleDecalVendorBuy(const AcDecal::FRequest& Request, double Now);
	bool SyncDecalVendorLocked(double Now);
	void PruneDecalVendorBuyLocked();
	void StageDecalVendorSplitLocked(uint32 SourceId, uint32 ItemId, double Now);
	AcDecal::EResult SetVendorSellLineLocked(uint32 ItemId, uint32 Quantity, uint32 SplitSlot, bool bReplace, double Now);
	bool CanSetVendorBuyLineLocked(uint32 ItemId, int64 Quantity) const;
	bool SetVendorBuyLineLocked(uint32 ItemId, int64 Quantity);
	void ClearVendorStageLocked(bool bBuy, bool bSell);
	bool MatchesVendorStageLocked(const FAcNativeVendorCommand& Command) const;
	void CompleteVendorStageLocked(uint32 ResultState);
	bool StageSalvageItemLocked(uint32 ItemId, bool bPreview, bool bExpandContents, FString& OutReason);
	EAcNativeGameplayResult QueueSalvageLocked(const FAcNativeSalvageCommand& Command);
	bool PlanTargetedInventoryUse(const AcCore::FInventoryIntent& Intent, double Now);
	bool SendInventoryDecision(uint32 ItemId, double Now, bool bObserveWorldUse = true);
	void ObserveSpellEndowment();
	void ObserveBurdenLocked();
	void SendSalvage(const FAcNativeSalvageCommand& Command, double Now);
	bool SendSalvageRequest(const std::optional<AcCore::FCreateTinkeringTool>& Request, uint64 RequestId, double Now);
	void ObserveSalvage(const AcCore::FInboundMessage& Message);
	void TrackSalvageCombinationLocked(const AcCore::FCreateTinkeringTool& Request);
	void ObserveSalvageCombinationLocked(const AcCore::FInboundMessage& Message, const AcCore::FInventoryEvent* Event);
	void CompleteSalvageLocked(const AcCore::FSalvageResult& Result);
	void SetSalvageResultLocked(uint64 RequestId, uint32 TerminalState, uint32 ErrorCode);
	void ExpireSalvage(double Now);
	void ObserveConfirmation(const uint8* Data, size_t Size, double Now, uint32 DecalRecordSequence = 0);
	void SendConfirmation(const FAcNativeConfirmationAnswer& Answer, double Now);
	AcDecal::EResult ReplyToCraftConfirmation(uint32 Type, uint32 Context, bool bAccepted);
	void AdvanceCraftingPrompt(double Now);
	void ExpireCraftingPrompt(double Now);
	void ResumeConfirmedCraftUse(double Now);
	void ObserveSocial(const AcCore::FInboundMessage& Message);
	void PumpFellowshipUpdates();
	void PumpAllegianceRefresh();
	void AppendAllegianceInfoLocked(const AcCore::FAllegianceInfoResponse& Info);
	void ObserveSocialConfirmation(const AcCore::FConfirmationEvent& Event);
	void SendSocial(const FAcNativeSocialCommand& Command);
	AcDecal::EResult ReplyToSocialConfirmation(uint32 Type, uint32 Context, bool bAccepted);
	bool SendServerConfirmation(uint32 Type, uint32 Context, bool bAccepted);
	void ObserveServerPopup(const AcCore::FInboundMessage& Message);
	bool ObserveServerQuestion(const AcCore::FConfirmationEvent& Event, uint32 RecordSequence, double Now);
	void PublishServerQuestion(uint32 Type, uint32 Context);
	void SendServerDialogAnswer(const FAcNativeServerDialogAnswer& Answer);
	AcDecal::EResult ReplyToServerQuestion(uint32 Type, uint32 Context, bool bAccepted);
	void BeginClientQuestion(EAcNativeClientQuestionAction Action, double Now, uint64 HousingRequestId = 0);
	void ObserveAbandonHouseQuery(const AcCore::FInboundMessage& Message);
	void ExpireAbandonHouseQuery(double Now);
	void SettleAbandonQuestion(uint64 RequestId, uint32 ResultState, uint32 ResultError);
	bool ConfirmItemUse(const FAcNativeInventoryCommand& Command);
	struct FClientQuestion
	{
		EAcNativeClientQuestionAction Action = EAcNativeClientQuestionAction::Suicide;
		uint32 Serial = 0;
		uint32 ObjectId = 0;
		uint16 Instance = 0;
		int32 PurchaseTime = 0;
		uint64 HousingRequestId = 0;
		AcCore::FObjectPosition HousePosition;
	};
	void PublishClientQuestion(FClientQuestion Question, const char* Prompt);
	bool AnswerClientQuestion(const FClientQuestion& Question, bool bAccepted);
	void PumpGameplay(double Now);
	void ObservePlayerState(const AcCore::FInboundMessage& Message);
	bool IsPlayerOptionEnabled(uint32 OptionId) const;
	void ApplyPlayerState(const FAcNativePlayerStateCommand& Command, double Now);
	void SendPlayerStateAction(const AcCore::FPlayerStateAction& Action);
	void TickPlayerOptions(double Now);
	void FlushPlayerOptions();
	/** #5387: the kept windows' visibility the host last showed, stored in the player module (the logoff's write). */
	void StoreKeptWindowVisibility(double Now);
	void PostGameplayNotice(const TCHAR* Text, bool bScreen = true);
	AcDecal::EResult SendSpellCast(uint32 SpellId, uint32 Selection, uint64 DecalTicket = 0);
	void PumpDecalAction(double Now);
	void PublishServerChatLocked(FAcNativeUiEvent Event, const uint8* Data, size_t Size, double Now);
	void PublishResolvedServerChatLocked(FAcNativeUiEvent Event);
	AcDecal::EResult AnswerServerChatOffer(const AcDecal::FRequest& Request, double Now);
	void ReleaseServerChatOffers(double Now);
	void ServeDecalReplayLog();
	// #5956: the Decal requests a plugin host makes before a character is in the world (EnterCharacter only).
	void PumpDecalPreWorld();
	AcDecal::EResult EnterDecalCharacter(const AcDecal::FRequest& Request);
	// Typed lines go to the Decal plugins first; an uneaten line then takes the normal path.
	EAcNativeGameplayResult SubmitChatCommand(const FString& Command);
	bool IsRangedSpeechHeardLocked(const FAcNativeGameplayText& Text) const;
	EAcNativeGameplayResult SubmitParsedChat(FAcNativeChatCommand Command);
	EAcNativeGameplayResult SubmitRoomOption(const FAcNativeRoomOption& Option);
	uint32 ResolveRoomChatLocked(EAcNativeChatRoom Room) const;
	void SendChat(const FAcNativeChatCommand& Command, double Now);
	void SendAfk(const AcCore::FAfkCommand& Command);
	void ObserveAfkLocked(const AcCore::FInboundMessage& Message);
	void ObserveAvailableHousesLocked(const AcCore::FInboundMessage& Message);
	void ObservePlayScriptLocked(const AcCore::FInboundMessage& Message, double ScriptTime);
	void ObserveTeleportStampLocked(uint16 TeleportStamp);
	void PlayTypedScriptLocked(const AcCore::FPlayScriptType& Script, double ScriptTime);
	void PublishPlayedScriptLocked(uint32 ObjectId, uint32 ScriptId, uint64 Ticket, double Now, double ScriptTime);
	void ObserveSoundLocked(const AcCore::FInboundMessage& Message);
	void PlayHookSounds();
	void PlayHookSoundsLocked(const std::vector<AcCore::FHookSound>& Sounds);
	void PlayHookSoundLocked(const AcCore::FHookSound& Sound, const AcCore::FDatPlacedSound* LocalPlacement = nullptr);
	void QueueScriptSoundsLocked(uint32 ObjectId, uint16 Instance, uint32 ScriptId, double Now);
	void PlayDueScriptSoundsLocked(double Now);
	void StartPlacedScriptSoundsLocked(uint32 ObjectId, double Now);
	void PlayLocalPlacementSoundsLocked(double Now);
	bool RefreshLocalPlacementSoundsLocked(uint32 CellId, double Now);
	const AcCore::FDatSoundScript& LoadScriptSoundProgram(uint32 ScriptId);
	bool DoesScriptPlaySound(uint32 ScriptId);
	bool PassesSoundProbability(float Probability);
	void PlaySoundLocked(uint32 ObjectId, uint32 WaveId, uint32 SoundType, float Priority, float RingPriority,
		float Volume, uint64 Ticket = 0, const AcCore::FObjectPosition* LocalSource = nullptr);
	void PlayTerrainAmbienceLocked(double Now);
	void PublishSoundLocked(AcSoundEvent Event, const AcCore::FSoundPlacement& Placement, uint64 Ticket = 0);
	bool FindObjectPositionLocked(uint32 ObjectId, AcCore::FObjectPosition& OutPosition) const;
	static AcSoundEvents MakeSoundRing();
	void ObserveCharacterLocked(const AcCore::FInboundMessage& Message);
	void ObserveTitlesLocked(const AcCore::FInboundMessage& Message);
	void PumpTitleSelection();
	void PumpCharacterAdvance(double Now);
	void FinishCharacterAdvanceLocked(uint32 TerminalState, uint32 ErrorCode);
	bool SendChatPose(FString& InOutText, double Now);
	void EnsureChatPoses();
	// Post a local command's reply to the chat window without sending a server action.
	void AnswerLocalCommand(const FAcNativeLocalCommand& Command);
	void ObserveTellLocked(const FAcNativeGameplayText& Text);
	bool IsChatSquelchedLocked(const FAcNativeGameplayText& Text, bool bCheckSpeaker) const;
	EAcNativeGameplayResult RequestSquelch(const FAcNativeSquelchCommand& Command);
	void SendSquelch(const FAcNativeSquelchCommand& Command);
	void ObserveSquelchLocked(const AcCore::FCommunicationEvent& Event);
	void ExpireSquelch(double Now);
	void ObserveRoomMembershipLocked(const AcCore::FInboundMessage& Message);
	void HandleRoomChat(const uint8* Data, size_t Size);
	void ExpireChatReceipts(double Now);
	void SendChatOffers(double Now);
	void SendChatLinkClicks();
	bool AnswerChatOffer(uint32 Sequence, bool bEaten, double Now);
	bool AcknowledgeChatOffer(uint32 Sequence, double Now);
	void ReleaseChatOffers(double Now);
	// A plugin's LF-separated lines, shown locally in both chat views and never sent.
	AcDecal::EResult ShowDecalText(uint32 Color, uint32 Window, uint32 Flags, const FString& Text);
	// A plugin's command line no plugin ate, handled as a typed line and not offered to the plugins again.
	AcDecal::EResult RunDecalCommand(const FString& Line);
	void HandleDecalRequest(double Now);
	// RynthLink (AcNativeSessionRynth.cpp): the connection's pump, and the typed lines Rynth registered.
	void OpenRynthLink();
	void PumpRynthLink(double Now);
	void ObserveRynthPhase(EAcNativeSessionPhase InPhase, EAcNativeSessionPhase PreviousPhase);
	bool IsRynthCommandLocked(const FString& Line) const;
	bool QueueRynthCommandLocked(const FString& Line);
	// Rynth's game actions (AcNativeSessionRynthActions.cpp), each mapped onto the session's typed operation.
	void RunRynthActions(const TArray<FAcRynthLinkAction>& Actions, double Now);
	AcCore::RynthLink::EActionStatus RunRynthAction(const AcCore::RynthLink::FAction& Action, double Now);
	AcCore::RynthLink::EActionStatus RunRynthAttack(const AcCore::RynthLink::FAction& Action, double Now);
	AcCore::RynthLink::EActionStatus RunRynthChat(const AcCore::RynthLink::FAction& Action);
	AcCore::RynthLink::EActionStatus RunRynthSalvage(const AcCore::RynthLink::FAction& Action, double Now);
	AcCore::RynthLink::EActionStatus RunRynthInventory(const AcCore::FInventoryIntent& Intent, double Now);
	AcCore::RynthLink::EActionStatus SendRynthCombat(uint32 ActionType, double Now);
	// True when an outgoing use or cast is one Rynth asked for (sent inside RunRynthAction), not the player's own.
	// It also answers a combat action of Rynth's that was waiting for this send.
	bool TakeRynthEcho(const std::vector<uint8_t>& Message);
	// A waiting combat action that was never sent is refused.
	void ExpireRynthCombatResults(double Now);
	// Rynth's movement frames (KEY to JUMP) onto RynthDrive, in the order Rynth sent them.
	void RunRynthMoves(const TArray<AcCore::RynthLink::FMoveRequest>& Moves, double Now);
	// Drops the panels' textures and frame: they were the last connection's.
	void ResetRynthUiLocked();
	// The buttons Rynth holds now (FAcNativeRynthDrive::GetButtons with the player's jump charge).
	uint32 GetRynthMotion(double Now);
	// The command endpoint (re/wire/native-command-endpoint.md): a tool's typed line, with or without Decal.
	void OpenCommandEndpoint();
	void PumpCommandEndpoint();
	AcDecal::EResult AnswerCommandRequest(const AcDecal::FRequest& Request, const FString& Line);
	// Decal's SetCombatMode: the stance toggle's request for a named stance.
	AcDecal::EResult SetDecalCombatMode(const AcDecal::FRequest& Request, double Now);
	// A plugin's melee attack request, applied as the ordinary combat inputs (#7033).
	AcDecal::EResult RequestDecalAttack(const AcDecal::FRequest& Request, double Now);
	void FinishSpellCast(AcDecal::EResult Result, uint32 Detail = 0);
	AcDecal::EResult SelectDecalItem(uint32 ObjectId);
	void UseDecalItem(const AcDecal::FRequest& Request, uint64 Ticket, double Now);
	AcDecal::EResult MakeDecalInventoryIntent(const AcDecal::FRequest& Request, AcCore::FInventoryIntent& OutIntent) const;
	void HandleDecalInventory(const AcDecal::FRequest& Request, uint64 Ticket, double Now);
	void SendDecalInventory(const AcCore::FInventoryIntent& Intent, uint64 Ticket, double Now, bool bReplyOnSend = false);
	AcDecal::EResult ReplyToDecalConfirmation(const AcDecal::FRequest& Request);
	AcDecal::EResult PresentDecalConfirmation(const AcDecal::FRequest& Request);
	void ObserveDecalConfirmation(const AcCore::FConfirmationEvent& Event, uint32 RecordSequence, double Now);
	bool IsDecalPromptDeferred(uint32 Type, uint32 Context) const;
	void PublishDecalPrompt(uint32 Type, uint32 Context);
	void RecordDecalVendorClose(uint32 VendorId);
	void PumpCombat(double Now);
	AcCore::ECombatMode GetPhysicalAttackBindingModeLocked(AcCore::ECombatMode Mode) const;
	void SendVendor(const FAcNativeVendorCommand& Command, double Now);
	void SendTrade(const FAcNativeTradeCommand& Command, double Now);
	void TickHousing(double Now);
	/** #6481: closes the vendor, the open container and the trade once the player is out of their range, as retail. */
	void TickApproachRanges(double Now);
	void TickBook(double Now);
	// Rebuilds the selection indicator on the transport thread, which owns the Setup cache.
	void TickSelectionIndicator();
	void TickLinkStatus(double Now);
	void ApplyBookRequest(const FAcNativeBookCommand& Command);
	bool SendBookAction(AcCore::EBookActionType Type, uint32 BookId, int32 Page, std::string_view Text);
	void PublishBookLocked();
	void SendHousingPayment(const FAcNativeHousingPayment& Payment, double Now);
	void SendHousingManagement(const FAcNativeHousingManagement& Request, double Now);
	void SendInventory(const FAcNativeInventoryCommand& Command, double Now);
	void PostInventoryUseNotice(uint32 ItemId, uint32 TargetId = 0);
	void CreateItemShortcut(uint32 ObjectId, TOptional<double> PickupTime, uint32 OpenPackId = 0);
	void FinishInventory(uint32 ResultState, uint32 ResultError, uint32 ServerError, const TCHAR* Text = nullptr);
	// re/wire/native-inventory-actions.md: a sent direct Use waits for UseDone without holding the item route.
	bool IsInventoryBusyLocked() const;
	bool IsUseAwaitingDone() const;
	void ExpireInventory(double Now);
	// Decal's BusyState and BusyStateID: the item action sent and awaiting the server (#7077).
	void PublishDecalBusyState();
	void HoldInventoryLocked();
	void ReleaseUseAwaitingDone();
	void ObserveInventory(const AcCore::FInboundMessage& Message);
	void ResumeInventoryWield(double Now);
	void ObserveRemoteMovementLocked(const AcCore::FInboundMessage& Message, double Now, bool bAfterPhysics);
	void UpdateObjectVisibilityLocked(uint32 PlayerCell, double Now);
	void AdvanceMovement(double Now, bool bEndBeforeSmartBox);
	void ApplyMovementInput(const FAcNativeMovementInput& Input, double Time);
	void ApplyMovementAction(EAcNativeMovementAction Action, double Now);
	void ApplyAnimationEmote(uint32 Command, double Now);
	void StopHeldMovement();
	void SetPlayerAutorun(bool bOn);
	bool IsAutorunActive();
	void ResetMovementActions();
	void PumpMovement(double Now);
	TOptional<FAcNativeViewerPose> ResolveViewer(const AcCore::FPlayerMovementSnapshot& Movement,
		const std::vector<AcCore::FRemoteMovementSnapshot>& RemoteSnapshot, double PhysicsSeconds);
	TOptional<FVector> FindCombatCameraTargetLocked(const std::vector<AcCore::FRemoteMovementSnapshot>& RemoteSnapshot) const;
	bool FlushMovementActions();
	bool UpdateTeleportLocked(double Now);
	bool PumpSelectionQueries();
	const AcCore::FPublicWeenieDesc* FindSelectionDescriptionLocked(uint32 ObjectId) const;
	bool ChangeSelectionLocked(uint32 ObjectId);
	void LoseSelectionLocked();
	void PumpSelectionRangeLocked(double Now, bool bInPortal);
	void ObserveCombatAutoTargetLocked(const AcCore::FInboundMessage& Message, double Now);
	void PumpCombatAutoTargetLocked(double Now, bool bInPortal);
	void TrackStackSelectionLocked(uint32 SourceId, double ResponseDeadline);
	bool ObserveStackSelectionLocked(const AcCore::FInboundMessage& Message, double Now);
	void TrackSplitPlacementLocked(uint32 SourceId, double ResponseDeadline);
	void ObserveSplitPlacementLocked(const AcCore::FInboundMessage& Message, double Now);
	void ObserveInventorySelectionLocked(const AcCore::FInboundMessage& Message, uint32 OwnedSelection,
		uint32 OwnedPreviousSelection, double Now);
	void ApplySelectionKey(uint32 RetailAction);
	void ObserveSelectionQueriesLocked(const AcCore::FInboundMessage& Message);
	void PumpRequests(double Now);
	void PumpCharacterEntry(double Now);
	void BeginCharacterLogoff(double Now);
	void PumpCharacterLogoff(double Now);
	void FinishCharacterLogoff(double Now);
	void ConfirmCharacterLogoff();
	void BeginClose(EAcNativeSessionError InError);
	void Disconnect();
	void FinishDatNegotiation();
	// #7539: server DAT patches go into this server's overlay (AcCore/AcDatOverlay.h), AcNativeSessionDatPatch.cpp.
	void OpenDatOverlay();
	void AnswerDatInterrogation();
	void BeginDatPatch(const AcCore::FDddBegin& Begin, double Now);
	void ReceiveDatPatch(const uint8* Data, size_t Size, double Now);
	void ObserveDatPatchProgress(double Now, bool bProgress);
	void PumpDatPatch(double Now);
	void PumpWorldDatRequests();
	void PublishRoster(const AcCore::FCharacterList& List);
	bool PumpCharacterCreation(double Now);
	void ObserveCharacterCreation(const uint8* Data, size_t Size);
	FString CharacterCreationFailureText(uint32 Result) const;
	FString ReadLocalizedCharacterMessage(uint32 TableKey, const char* Token, const FString& Fallback) const;
	FString CharacterLoginFailureText(uint32 Result) const;
	void ObserveCharacterLoginError(const uint8* Data, size_t Size, bool bLoggingOff);
	void FinishCharacterCreation(FAcNativeSessionUpdate::FCharacterMutationResult::EState Result, const FString& Message);
	bool IsCharacterMutationPendingLocked() const;
	bool PumpCharacterDeletion(double Now);
	std::vector<uint8_t> TakeCharacterDeletionRequest();
	void ObserveCharacterDeletion(const uint8* Data, size_t Size);
	void FinishCharacterDeletion(FAcNativeSessionUpdate::FCharacterMutationResult::EState Result, const FString& Message);
	bool PumpCharacterRestore(double Now);
	bool ObserveCharacterRestoreLocked(const AcCore::FCharacterCreateResponse& Response);
	void FinishCharacterRestore(FAcNativeSessionUpdate::FCharacterMutationResult::EState Result, const FString& Message);
	void HandleMessage(const uint8* Data, size_t Size, uint32 DecalRecordSequence, double Now, bool bAfterPhysics = false,
		uint32 StartupAdmission = 0);
	void HandleGameplayText(const uint8* Data, size_t Size);
	void HoldEntryText(const uint8* Data, size_t Size);
	void StartEntryUiEventsLocked();
	void TakeEntryReplayLocked(uint32& InOutLastSeq) const;
	// UpdateMutex protects the UI event cursor and its ring.
	void AppendUiEvent(FAcNativeUiEvent Event);
	void SendEnterWorld();
	std::optional<std::vector<uint8_t>> TakeInitialLoginComplete();
	void ConfirmEnterWorld(std::vector<uint8_t> LoginComplete);
	void LoadAllegianceTitles();
	void ConfigureOriginalViewTextureDetail(uint32 ProductId);

	static constexpr uint16 GameQueue = 3;
	static constexpr uint16 LoginQueue = 4;
	static constexpr uint16 DatabaseQueue = 5;
	static constexpr double LoginTimeoutSeconds = 45.0;
	static constexpr double ItemUseInterval = 0.2;
	static constexpr double InventoryResponseSeconds = 15.0;
	static constexpr double CraftQuestionSeconds = 30.0;
	static constexpr uint32 AllegianceConfirmationType = 1;
	static constexpr uint32 FellowshipConfirmationType = 4;
	static constexpr uint32 CraftChanceType = 5;

	ISocketSubsystem& Sockets;
	const FString Host;
	const uint16 Port;
	const AcCore::FClientRuleProfile& ClientRules;
	const FString Account;
	const FString DatDirectory;
	const FString OverlaySourceKey;
	const bool bDecalEndpoint = false;
	AcCore::FDatChatPoseTable ChatPoses;
	bool bReadChatPoses = false;
	// The character list's Turbine chat flag, which /version reports (#5970).
	std::atomic<bool> bUsingTurbineChat{false};
	FString Password;
	TUniquePtr<FRunnableThread> Thread;
	FUniqueSocket Socket;
	FInternetAddr* SendAddress = nullptr;
	AcCore::FTransportConnection Connection;
	mutable FAcNativeStartupDiagnostics Startup;
	// Created (or dropped when it cannot open) outside UpdateMutex at thread start, before any locked publication;
	// reset only under UpdateMutex after that. Game-thread readers dereference it only under the lock, in world.
	TUniquePtr<FAcNativeDecalChannel> Decal;
	FString DecalEndpoint; // UpdateMutex
	// Transport thread only: opened at login, closed when the session closes.
	TUniquePtr<FAcNativeActionPipe> Commands;
	FString CommandEndpoint;
	// RynthLink: set before Start. The link itself and the Rynth* pacing state are transport thread only.
	bool bRynthLinkEnabled = false;
	TUniquePtr<FAcNativeRynthLink> RynthLink;
	std::vector<std::string> RynthCommandPrefixes; // UpdateMutex, empty while Rynth is not ready
	TArray<FString> QueuedRynthCommands; // UpdateMutex
	bool bRynthWasConnected = false;
	bool bRynthInvalidActionLogged = false;
	// Set while RunRynthActions runs one action, whose game actions go out synchronously: whether it sent one and, for
	// an item action, how it ended unsent.
	struct FRynthSend
	{
		bool bActive = false;
		bool bSent = false;
		uint32 InventoryError = 0;
		// The game action types it sent.
		TArray<uint32, TInlineAllocator<2>> SentTypes;
		// Nonzero: a combat action the combat bar holds until the character is ready; it is answered when it goes.
		uint32 WaitingType = 0;
	};
	FRynthSend RynthSend;
	// Tracked combat actions waiting to be sent, answered by the send or refused at the deadline.
	struct FRynthCombatResult
	{
		uint32 Id = 0;
		uint32 ActionType = 0;
		double Deadline = 0.0;
		// What Rynth asked for: the target, height and power of an attack, or the stance. A send that differs (the
		// player changed the held attack) is refused.
		uint32 Object = 0;
		uint32 Second = 0;
		float Power = 0.0f;
	};
	TArray<FRynthCombatResult> RynthCombatResults;
	TOptional<uint32> RynthSentSelection;
	// Rynth's panels, shared with the game thread under UpdateMutex.
	struct FRynthUiShared
	{
		bool bReady = false;
		// Unique in the process for each connection: 0 until the first one is ready.
		uint32 Generation = 0;
		uint32 Revision = 0;
		TArray<AcCore::RynthLink::FUiTexture> Textures;
		FAcRynthUiFrameRef Frame;
		FAcNativeRynthUiView View;
		bool bViewChanged = false;
		std::vector<uint8_t> Input;
	};
	FRynthUiShared RynthUi; // UpdateMutex
	// The panel input waiting for the transport thread is bounded; past it, events are dropped.
	static constexpr size_t MaxQueuedRynthUiInputBytes = 1024u * 1024u;
	TOptional<AcCore::FObjectPosition> RynthSentPose;
	bool bRynthSentGrounded = false;
	double RynthPoseTime = 0.0;
	double RynthClockTime = 0.0;
	bool bPreferStandardObjectTextures = true; // UpdateMutex
	enum class EChatOfferState : uint8
	{
		Open,
		Eaten,
		Release,
	};
	struct FChatOffer
	{
		uint32 Sequence = 0;
		FString Line;
		double Deadline = 0.0;
		EChatOfferState State = EChatOfferState::Open;
		bool bAcknowledged = false; // the sidecar has it and its plugins are running
	};
	TArray<FString> QueuedChatOffers; // UpdateMutex
	TArray<FChatOffer> PendingChatOffers; // transport thread, in typed order
	struct FServerChatOffer
	{
		uint32 Sequence = 0;
		FAcNativeUiEvent Event;
		double Deadline = 0.0;
		EChatOfferState State = EChatOfferState::Open;
		bool bAcknowledged = false;
		bool bPreserveCombatFeedback = false;
	};
	void PublishServerChatOfferLocked(FServerChatOffer& Offer);
	TArray<FServerChatOffer> PendingServerChatOffers; // UpdateMutex, in publication order
	uint32 NextServerChatOfferSequence = 0; // Keep advancing across character changes.
	static constexpr int32 MaxServerChatOffers = 128;
	static constexpr int32 MaxEntryText = 32;
	AcCore::FChatRoomTracker ChatRooms{}; // UpdateMutex
	TMap<uint32, double> PendingChatReceipts; // transport thread
	FString LastNamedTellRecipient; // UpdateMutex
	uint32 LastIncomingTeller = 0; // UpdateMutex
	FString LastIncomingTellerName; // UpdateMutex
	uint32 NextRoomRequest = 0; // transport thread
	uint32 NextChatOfferSequence = 0; // transport thread
	// Long enough for the sidecar to pick a line up (it acknowledges, or answers a quick plugin), short
	// enough that ordinary chat does not feel slow when no sidecar is running.
	static constexpr double ChatOfferSeconds = 0.3;
	// An acknowledged offer waits this long for the plugins' answer.
	static constexpr double ChatAnswerSeconds = AcDecal::ActionTimeoutMilliseconds / 1000.0;
	static constexpr int32 MaxQueuedChatOffers = 16;
	struct FChatLinkClick
	{
		uint32 Id = 0;
		FString Text;
	};
	TArray<FChatLinkClick> QueuedChatLinkClicks; // UpdateMutex
	AcCore::ETransportState State = AcCore::ETransportState::Idle;
	std::optional<double> Deadline;
	double ApplicationDeadline = TNumericLimits<double>::Max();
	std::string AccountBytes;
	std::optional<AcCore::FCharacterList> PendingRoster;
	// Transport thread only: it changes outside UpdateMutex. Game-thread methods read the published Update.Phase.
	EAcNativeSessionPhase Phase = EAcNativeSessionPhase::Connecting;
	EAcNativeSessionError Error = EAcNativeSessionError::None;
	uint32 SelectedId = 0;
	// Written outside UpdateMutex while Entering; game-thread readers check Update.Phase == InWorld under the lock
	// first, and the locked Publish(InWorld) orders the write before them.
	uint32 PlayerId = 0;
	bool bSentDatEnd = false;
	// Transport thread only: the records a BeginDDD offered and still to arrive, and when an offer that stops
	// arriving is given up (retail waits forever; a login must not).
	AcCore::FDddPatchTracker DatPatch;
	double DatPatchDeadline = TNumericLimits<double>::Max();
	static constexpr double DatPatchStallSeconds = 120.0;
	bool bLogoffConfirmed = false;
	bool bAwaitingLogoff = false;
	bool bInitialLoginCompleteTaken = false;

	std::atomic<bool> bCloseRequested{false};
	std::atomic<bool> bFinished{false};
	std::atomic<bool> bCharacterLogoffRequested{false};
	double LogoffVisualStart = 0.0; // UpdateMutex
	bool bLogoffCovered = false; // UpdateMutex
	// #5934: a plugin host runs for the Decal endpoint, so plugins see typed lines and prompts first.
	std::atomic<bool> bDecalHostActive{false};
	std::atomic<uint8> CreatureSeparation{0};
	std::atomic<float> SeparationGain{AcCore::FCreatureSeparationTuning{}.Gain};
	std::atomic<float> SeparationMaxSpeed{AcCore::FCreatureSeparationTuning{}.MaxSpeed};
	std::atomic<float> SeparationTolerance{AcCore::FCreatureSeparationTuning{}.Tolerance};
	// ADR 0060 Firm Melee Stops, from the game thread; read where the player's movement advances.
	std::atomic<float> ArrivalSlideScale{1.0f};
	std::atomic<uint32> RequestedCharacter{0};
	std::atomic<uint32> LastActionSequence{0};
	mutable FCriticalSection UpdateMutex;
	FAcNativeSessionUpdate Update;
	std::optional<AcCore::FCharacterCreation> QueuedCharacterCreation; // UpdateMutex
	uint32 NextCreationRequest = 0; // UpdateMutex
	double CharacterCreationDeadline = 0; // transport thread
	TOptional<uint64> QueuedCharacterDeletionRevision; // UpdateMutex
	uint32 NextDeletionRequest = 0; // UpdateMutex
	double CharacterDeletionDeadline = 0; // transport thread
	bool bCharacterDeletionSent = false; // transport thread
	TOptional<uint64> QueuedCharacterRestoreRevision; // UpdateMutex
	uint32 NextRestoreRequest = 0; // UpdateMutex
	double CharacterRestoreDeadline = 0; // transport thread
	bool bCharacterRestoreSent = false; // transport thread
	AcCore::FShadowState WorldState;
	TMap<uint32, FAcNativeAppraisalRef> RetainedAppraisals; // UpdateMutex, at most 256
	uint32 AppraisalRevision = 1; // UpdateMutex
	uint32 NextInscriptionSequence = 0; // UpdateMutex
	bool bInscriptionQueued = false; // UpdateMutex
	FAcNativeInscriptionResult InscriptionResult; // UpdateMutex
	mutable AcCore::FDatRegionLighting RegionLighting; // UpdateMutex, latches the last outdoor sun.
	mutable AcWeatherPublication WeatherPublication; // UpdateMutex
	mutable FAcNativePlacementSamples PlacementSamples; // UpdateMutex
	// The celestial cast's epoch, which bumps when the visible bodies change (re/wire/native-region-sky.md).
	mutable uint32 SkyEpoch = 0; // UpdateMutex
	mutable uint32 SkySignature = 0; // UpdateMutex
	mutable std::vector<AcCore::FRegionSkyRow> SkyRows; // UpdateMutex
	std::optional<double> ServerClockOffset; // UpdateMutex
	AcCore::FPlayerMovement PlayerMovement{true}; // Transport thread, including its resident physics data.
	FAcNativeTeleportHold TeleportHold; // UpdateMutex
	AcCore::FRemoteMovement RemoteMovement;
	struct FQueuedSmartBoxMessage
	{
		std::vector<uint8_t> Bytes;
		uint32 DecalRecordSequence = 0;
		uint32 StartupAdmission = 0;
	};
	AcCore::TNativeSmartBoxFrames<FQueuedSmartBoxMessage> SmartBoxFrames;
	AcCore::FPlayerMovementSnapshot MovementSnapshot; // UpdateMutex, published by the transport thread.
	struct FViewerSource
	{
		uint64 WorldEntrySequence = 0;
		uint16 TeleportStamp = 0;
		uint32 ViewGeneration = 0;
		bool operator==(const FViewerSource&) const = default;
	};
	struct FViewerRequest
	{
		FViewerSource Source;
		FAcNativeViewerControls Controls;
		uint64 RequestFrame = 0;
	};
	TOptional<FViewerRequest> RequestedViewer; // UpdateMutex.
	TOptional<FAcNativeViewerPose> PublishedViewer; // UpdateMutex.
	TOptional<FViewerSource> ActiveViewerFollow; // Transport thread.
	FAcOriginalViewFollow ViewerFollow; // Transport thread.
	uint32 AppliedViewerResetSequence = 0; // Transport thread.
	double MovementSnapshotSeconds = 0.0; // UpdateMutex.
	double NextObjectVisibilityCheck = 0.0;
	std::vector<AcCore::FRemoteMovementSnapshot> RemoteMovementSnapshot;
	mutable FAcNativeCreatureDeath CreatureDeath;
	std::vector<AcCore::FRemoteObjectAttachment> AttachmentSnapshot;
	mutable FAcNativeAppearance WorldAppearance; // UpdateMutex, caches DAT-derived frame colors.
	struct FOriginalViewRoomRegistration
	{
		uint32 PoseCell = 0;
		uint16 Instance = 0;
		TArray<uint32, TInlineAllocator<2>> Rooms;
	};
	TMap<uint32, FOriginalViewRoomRegistration> OriginalViewRoomRegistrations; // UpdateMutex
	mutable bool bCaptureOriginalViewRooms = false; // UpdateMutex
	void PublishOriginalViewRoomRegistrations();
	struct FTimedMovementInput
	{
		FAcNativeMovementInput State;
		double Time = 0.0;
	};
	TArray<FTimedMovementInput> MovementInputs;
	FAcNativeMovementInput LastMovementInput;
	double LastMovementInputTime = 0.0;
	// Transport thread: what the player's movement last applied, and the once-pressed keys' state (#5767).
	FAcNativeMovementInput AppliedMovementInput;
	uint32 HeldMovementButtons = 0;
	uint32 StopLatchButtons = 0;
	uint16 AppliedTeleportStamp = 0;
	uint32 AppliedServerTakeovers = 0;
	bool bPlayerAutorun = false;
	bool bAppliedAutorun = false;
	// A Decal plugin's held motions (AcDecal::PluginMotionButtons) as last applied.
	uint32 AppliedPluginMotion = 0;
	// The plugin's directions Stop ended, until the plugin releases them.
	uint32 StopLatchPluginButtons = 0;
	// The keys Rynth holds (RynthLink's KEY to JUMP; the drive keeps the player's Stop latch), as last applied.
	FAcNativeRynthDrive RynthDrive;
	uint32 AppliedRynthMotion = 0;
	bool bReapplyMovement = false;
	FAcNativeGameplayQueue GameplayCommands;
	FAcNativeHousing Housing; // UpdateMutex
	FAcNativeBook Book; // transport thread
	FAcNativeBookSnapshot PublishedBook; // UpdateMutex
	uint32 PublishedBookRevision = 0;
	uint32 NextBookRequest = 0; // UpdateMutex
	FAcNativeInventoryResult InventoryResult;
	// The abandoned Use a sent replacement reported, drained before InventoryResult: the replacement
	// can finish in the same step and fill that slot (UpdateMutex).
	FAcNativeInventoryResult ReleasedUseResult;
	AcCore::FInventoryDecision PendingInventory;
	struct FPendingGroundMerge
	{
		uint32 SourceRemaining = 0;
		uint32 TargetTotal = 0;
	};
	TOptional<FPendingGroundMerge> PendingGroundMerge;
	uint32 InventoryRevision = 1;
	// #5707: the burden the inventory last published, as weight and capacity (UpdateMutex).
	int32 PublishedBurdenWeight = 0;
	int32 PublishedBurdenCapacity = 0;
	FAcNativeExternalContainer ExternalContainer;
	uint32 PendingInventoryItem = 0;
	TOptional<uint32> PendingToolbarSelectionRevision;
	TOptional<AcCore::FInventoryIntent> PendingInventoryWield;
	bool bPendingExternalClose = false;
	bool bCreateShortcutAfterPickup = false; // transport thread, tied to PendingInventoryItem
	uint32 SelectedObjectId = 0;
	// Retail's one-slot selection history: the object the last selection change replaced (#5765). UpdateMutex.
	uint32 PreviousSelectedObjectId = 0;
	AcCore::ECombatMode AutoTargetMode = AcCore::ECombatMode::Unknown; // UpdateMutex
	TOptional<double> LastDefendedAttackTime; // UpdateMutex
	bool bCombatAutoTargetPending = false; // UpdateMutex
	struct FStackSelection
	{
		uint32 SourceId = 0;
		uint32 MergeTargetId = 0;
		uint32 PartialMergeTargetTotal = 0;
		uint32 SplitContainerId = 0;
		uint32 SplitAmount = 0;
		uint32 RemainingAmount = 0;
		uint32 WeenieClassId = 0;
		double Deadline = 0.0;
		bool bSplitConfirmed = false;
		TArray<uint32, TInlineAllocator<2>> NewStacks;
	};
	FStackSelection StackSelection; // UpdateMutex. A split description can arrive after operation completion.
	struct FUnresolvedGroundSplit
	{
		// Only set for an unambiguous ground split.
		uint32 SourceId = 0;
		double Deadline = 0.0;
	};
	FUnresolvedGroundSplit UnresolvedGroundSplit; // UpdateMutex. Survives selection changes.
	struct FPendingSplitPlacement
	{
		uint64 RequestId = 0;
		uint32 SourceId = 0;
		uint32 ContainerId = 0;
		uint32 Remainder = 0;
		uint32 CandidateId = 0;
		double Deadline = 0.0;
		bool bAmbiguous = false;
	};
	FPendingSplitPlacement PendingSplitPlacement; // UpdateMutex, until source acknowledgement.
	// UpdateMutex: the server's scripts as the bridge's rings carry them (#5818); readers copy them.
	AcScriptEvents ScriptEvents{};
	FAcNativeParticleEvents ParticleEvents; // UpdateMutex
	const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> PresentationAudit =
		MakeShared<FAcNativePresentationAudit, ESPMode::ThreadSafe>();
	void AppendScriptPresentationLocked(uint32 ObjectId, uint32 ScriptId, const AcCore::FDatAnimationHook& Hook,
		uint64 Ticket, double ScriptTime);
	void ObserveAnimationParticleLocked(const AcCore::FHookParticle& Particle);
	AcScriptTypeEvents ScriptTypeEvents{};
	// UpdateMutex: the server's sounds as the bridge's sound ring carries them (#5819), with this session's epoch.
	AcSoundEvents SoundEvents = MakeSoundRing();
	AcCore::FObjectPosition OriginalViewSoundListener{}; // UpdateMutex; zero cell uses the player.
	struct FQueuedSoundScript
	{
		uint32 Id = 0;
		double StartTime = 0.0;
		double EndTime = 0.0;
		size_t NextHook = 0;
	};
	struct FDelayedSoundScript
	{
		uint32 Id = 0;
		double ReadyTime = 0.0;
	};
	struct FScriptSoundQueue
	{
		uint16 Instance = 0;
		uint32 DefaultSetupId = 0;
		TArray<FQueuedSoundScript> Scripts;
		TArray<FDelayedSoundScript> Calls;
	};
	void AppendSoundScript(FScriptSoundQueue& Queue, uint32 ScriptId, double Now);
	void AdvanceSoundScripts(FScriptSoundQueue& Queue, uint32 ObjectId, double Now,
		const AcCore::FDatPlacedSound* LocalPlacement = nullptr);
	struct FLocalPlacementSoundQueue
	{
		AcCore::FDatPlacedSound Placement;
		FScriptSoundQueue Queue;
	};
	TOptional<uint32> LocalSoundScopeCell;
	TMap<uint64, FLocalPlacementSoundQueue> LocalPlacementSoundQueues;
	TMap<uint32, FScriptSoundQueue> ScriptSoundQueues;
	TMap<uint32, AcCore::FDatSoundScript> ScriptSoundPrograms;
	TMap<uint32, bool> AudibleScriptRoots;
	TSet<uint32> NewPlacedScriptOwners;
	// UpdateMutex: ParticleEvents' sequence when the last teleport began (its PlayerTeleport, else its new stamp).
	uint64 TeleportParticleSequence = 0;
	TOptional<uint16> TeleportParticleStamp; // UpdateMutex: the player's teleport stamp the cursor last saw.
	struct FTeleportParticleMark
	{
		uint16 Stamp = 0;
		uint64 Sequence = 0;
	};
	TOptional<FTeleportParticleMark> TeleportParticleMark; // UpdateMutex: the last PlayerTeleport's stamp and sequence.
	// The transport thread: retail's sound-table and probability rolls.
	FRandomStream SoundRandom{static_cast<int32>(FPlatformTime::Cycles())};
	bool bObservedAfk = false; // UpdateMutex: the AFK quality as ObserveAfkLocked last saw it (#5779).
	uint32 SelectionRevision = 0;
	uint32 SelectionIdentityRevision = 0; // Only changes when the selected object changes. UpdateMutex.
	AcSelectionIndicator PublishedSelectionIndicator{}; // UpdateMutex
	uint32 SelectionIndicatorRevision = 0; // UpdateMutex; unique across sessions in this process
	FAcNativeLinkStatusTracker LinkStatus; // transport thread
	AcLinkStatusSnapshot PublishedLinkStatus{}; // UpdateMutex
	uint32 LinkStatusRevision = 0; // UpdateMutex; unique across sessions in this process
	FAcNativeSelectionQueries SelectionQueries;
	AcCore::FSelectionRangeCheck SelectionRange;
	bool bOriginalSelectionView = false;
	bool bSelectedPartVisible = false;
	bool bSelectionProbeAwaitingFrame = false;
	uint64 PendingInventoryRequestId = 0;
	uint64 DecalInventoryTicket = 0;
	// The ticket succeeds once its first inventory action is sent (re/wire/decal-vtank-auto-wield.md).
	bool bDecalInventoryRepliesOnSend = false;
	double InventoryDeadline = 0.0;
	double SpellDeadline = 0.0;
	uint64 DecalSpellTicket = 0;
	bool bUseDoneUncertain = false;
	double LastItemUse = -ItemUseInterval;
	bool bInventoryQueued = false;
	// UpdateMutex: the pending action is a sent direct Use that only waits for its UseDone, and the next action
	// queued behind it will release that wait.
	bool bInventoryUseAwaitingDone = false;
	bool bInventoryUseReplacementQueued = false;
	FAcNativeCombat Combat;
	FAcNativeCombatSnapshot PublishedCombatSnapshot; // UpdateMutex
	AcCombatBar PublishedCombatBar{};
	uint32 PublishedCombatMode = 0;
	AcCore::ECombatMode PublishedRequestedCombatMode = AcCore::ECombatMode::Unknown;
	uint32 CombatRevision = 0;
	AcCore::FWieldedSpellEndowment ObservedEndowment;
	// SpellDat and bSpellDatReady are loaded outside UpdateMutex while Entering. Game-thread readers must check
	// Update.Phase == InWorld under the lock first: the locked Publish(InWorld) orders the load before them.
	AcCore::FSpellDat SpellDat;
	uint32 MagicRevision = 1;
	uint32 PlayerStateRevision = 1;
	uint32 OptionRevision = 1;
	uint32 PlayerDescriptionRevision = 0;
	uint32 CharacterRevision = 1;
	/** #5403: when each contract tracker row last arrived, on the platform clock; the revision of the trackers. */
	TMap<uint32, double> ContractReceipts; // UpdateMutex
	uint32 ContractRevision = 1; // UpdateMutex
	uint32 TitleRevision = 1;
	uint32 QueuedTitle = 0;
	// The game thread queues one advance. The game pump quotes, sends and reconciles it under UpdateMutex.
	struct FPendingCharacterAdvance
	{
		FAcNativeCharacterAdvanceRequest Request;
		uint32 Sequence = 0;
		std::optional<AcCore::FCharacterAdvanceQuote> SentQuote;
		uint64 BeforeXp = 0;
		uint32 BeforeCredits = 0;
		double Deadline = 0.0;
	};
	TOptional<FPendingCharacterAdvance> PendingCharacterAdvance;
	FAcNativeCharacterAdvanceResult CharacterAdvanceResult;
	uint32 CharacterAdvanceSequence = 0;
	std::optional<AcCore::FPlayerStateActions> PlayerState;
	/**
	 * #5387: the retail windows that keep their visibility, as Original View's host last showed them (window id bits):
	 * stored in the module at logoff (FlushPlayerOptions). Cleared with the login. UpdateMutex.
	 */
	uint32 KeptWindowsKnown = 0;
	uint32 KeptWindowsShown = 0;
	std::optional<AcCore::FQualityTables> QualityTables;
	FAcNativeAllegianceTitles AllegianceTitles;
	bool bSpellDatReady = false;
	FAcNativeVendorStatus Vendor;
	// UpdateMutex: the UI and SDK share one stage per vendor acquisition.
	struct FDecalVendorStage : FAcNativeVendorStageView
	{
		using FItem = FAcNativeVendorStageLine;
		double SplitDeadline = 0.0;
		bool bReplaceSplitSource = false;
	};
	FDecalVendorStage DecalVendorStage;
	TOptional<FAcNativeVendorCommand> PendingStagedVendor; // transport thread
	FAcNativeTradeStatus Trade;
	/** #6481: the approach-bound windows' range checks (TickApproachRanges). UpdateMutex. */
	FAcNativeApproachRange VendorRange;
	FAcNativeApproachRange ExternalContainerRange;
	FAcNativeApproachRange TradeRange;
	AcCore::FChessGame Chess;
	AcMiniGameSession ChessState{};
	AcMiniGameSession ChessSnapshot{};
	TUniquePtr<AcCore::FDatContainer> BarberPortal;
	AcCore::FBarberCatalog BarberCatalog;
	AcCore::FBarberAppearance BarberAppearance;
	FAcNativeBarberState Barber;
	FAcNativeBarberState BarberSnapshot; // UpdateMutex
	uint32 BarberRequestSequence = 0; // UpdateMutex
	struct FServerQuestion
	{
		uint32 Context = 0;
		uint32 Serial = 0;
		std::string Prompt;
	};
	TMap<uint32, FServerQuestion> ServerQuestions;
	FAcNativeServerDialogSnapshot ServerDialogs;
	TOptional<FClientQuestion> ClientQuestion;
	double AbandonHouseQueryDeadline = 0.0;
	uint64 AbandonHouseQueryRequestId = 0;
	bool bAbandonHousePromptPending = false;
	AcCore::FSalvagePanel Salvage;
	uint32 SalvageGeneration = 0;
	uint32 SalvageTool = 0;
	// Decal and Rynth still reserve the slot, with a UI request ID of zero.
	TOptional<uint64> SalvageRequest;
	double SalvageDeadline = 0.0;
	bool bAwaitingSalvageResult = false;
	AcCraftingOperationResult SalvageResult{};
	struct FPendingSalvageCombination
	{
		TSet<uint32> RemainingInputs;
		TMap<uint32, uint32> ExpectedUnits;
		TSet<uint32> KnownBags;
		TSet<uint32> CreatedBags;
	};
	TOptional<FPendingSalvageCombination> SalvageCombination;
	FAcNativeCraftingPrompt CraftingPrompt;
	struct FPendingCraftChance
	{
		uint32 Context = 0;
		FString Text;
		double Deadline = 0.0;
	};
	TArray<FPendingCraftChance> PendingCraftChances;
	std::optional<AcCore::FLocalCraftConfirmation> LocalCraftConfirmation;
	std::optional<AcCore::FUseWithTarget> ConfirmedCraftUse;
	double CraftingPromptDeadline = 0.0;
	double CraftingRequestDeadline = 0.0;
	bool bCraftingAnswerSent = false;
	uint32 SocialRevision = 0;
	uint32 SocialPromptGeneration = 0;
	std::vector<AcCore::FFriendData> SocialFriends;
	std::optional<AcCore::FSquelchDatabase> SocialSquelch; // UpdateMutex
	struct FPendingSquelch
	{
		FAcNativeSquelchCommand Command;
		double Deadline = 0.0;
	};
	TOptional<FPendingSquelch> PendingSquelch; // UpdateMutex
	bool bSquelchQueued = false; // UpdateMutex
	std::optional<AcCore::FSocialActionPrompt> SocialLocalPrompt;
	std::optional<bool> FellowshipOpenPreference;
	FAcNativeFellowshipChat FellowshipChat;
	bool bFellowshipUpdatesRequested = false;
	bool bAllegianceRefreshQueued = false; // transport thread
	FAcNativeSocialRequest FellowshipInvite;
	FAcNativeSocialRequest AllegianceInvite;
	FString SocialStatus;
	bool bSocialRefused = false;
	TArray<FAcNativeUiEvent> UiEvents;
	uint32 UiEventSequence = 0;
	// UpdateMutex (#5871): the server text that arrived while entering (the MOTD), in order, until the entry finishes;
	// where this entry's events start; and whether the first read after it has yet to start there.
	TArray<FAcNativeGameplayText> EntryText;
	uint32 UiEntrySequence = 0;
	mutable bool bEntryReplayPending = false;
};

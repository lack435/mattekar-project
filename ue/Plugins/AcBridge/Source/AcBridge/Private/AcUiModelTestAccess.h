#pragma once

// Automation-test access to the window models: a domain with its own model and no bridge, and
// the model's private writers, so a window test can show real data. Friended by each model it
// reaches (and its domain), next to the domain's own friend declaration.

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterDomain.h"
#include "AcCharacterOperationController.h"
#include "AcCharacterSheet.h"
#include "AcCharacterModel.h"
#include "AcBridgeInputWriter.h"
#include "AcChat.h"
#include "AcCraftingDomain.h"
#include "AcCraftingModel.h"
#include "AcBridgeReaderTypes.h"
#include "AcHousingDomain.h"
#include "AcHousingModel.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcJournalDomain.h"
#include "AcJournalModel.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcDungeonMapService.h"
#include "AcMapDomain.h"
#include "AcMapModel.h"
#include "AcMapWindow.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcNativeSocialState.h"
#include "AcSocialRequestWidget.h"
#include "AcNotificationsDomain.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSocialWidget.h"
#include "AcTitleDomain.h"
#include "AcTitleModel.h"
#include "AcUiAppraisals.h"
#include "AcUiChat.h"
#include "AcUiInventory.h"
#include "AcUiModDomain.h"
#include "AcUiModHotkeys.h"
#include "AcUiModLogic.h"
#include "AcUiModStorage.h"
#include "AcUiModel.h"
#include "AcUiNearby.h"
#include "AcUiPlayer.h"
#include "AcNativeSessionTypes.h"
#include "MattekarMapSubsystem.h"

#include "Misc/Paths.h"
#include "UObject/Package.h"

/** AcUiModel.cpp: a copied-out appraisal as the model presents it. */
FAcUiAppraisal AcMakeUiAppraisal(const FAcUiAppraisalEvent& E);

struct FAcUiModelTestAccess
{
	static void DispatchUiEvents(UAcUiModel& Model, TConstArrayView<FAcUiEvent> Events)
	{
		Model.DispatchUiEvents(Events);
	}

	static void SetVitals(UAcUiModel& Model, const FAcUiVitals& Vitals)
	{
		Model.Vitals = Vitals;
	}

	/** Replace the UI model's radar snapshot, as a frame's v32 side table does. */
	static void SetRadar(UAcUiModel& Model, const FAcUiRadarState& Radar)
	{
		Model.Radar = Radar;
	}

	static void ApplyNameplates(UAcUiModel& Model, const AcNameplateFrame& Frame)
	{
		AcNameplateRoster::CopyFrame(Frame, Model.Nameplates);
	}

	/** Replace the UI model's selection snapshot, as the selection channel does (no event). */
	static void SetSelection(UAcUiModel& Model, const FAcUiSelection& Selection)
	{
		Model.Selection = Selection;
	}

	/** A selection snapshot the bridge reader copied out, presented as the model's tick does (OnSelectionChanged fires). */
	static void ApplySelectionState(UAcUiModel& Model, FAcSelectionState State)
	{
		Model.ApplySelection(MoveTemp(State));
	}

	/** A new selection, as the selection channel delivers it: a new target drops the cached appraisal (OnSelectionChanged fires). */
	static void ChangeSelection(UAcUiModel& Model, const FAcUiSelection& Selection)
	{
		if (Model.Selection.bValid != Selection.bValid || Model.Selection.bHasTarget != Selection.bHasTarget ||
			Model.Selection.SelectedIid != Selection.SelectedIid)
		{
			Model.LastAppraisal = FAcUiAppraisal();
		}
		Model.Selection = Selection;
		Model.OnSelectionChanged.Broadcast(Model.Selection);
	}

	/** An appraisal arriving on the ui-event ring: cached when it is the selection's (OnAppraisal fires). */
	static void ReceiveAppraisal(UAcUiModel& Model, const FAcUiAppraisal& Appraisal)
	{
		Model.IngestAppraisal(Appraisal);
	}

	/** An appraisal record as a backend copies it out, through the model's own conversion (OnAppraisal fires). */
	static void ReceiveAppraisalEvent(UAcUiModel& Model, const FAcUiAppraisalEvent& Event)
	{
		Model.IngestAppraisal(AcMakeUiAppraisal(Event));
	}

	/** A Magic domain holding an empty model, never initialized against a bridge. */
	static UAcMagicDomain* MakeMagicDomain()
	{
		UAcMagicDomain* Domain = NewObject<UAcMagicDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcMagicModel>(Domain);
		return Domain;
	}

	/** Give the domain its Magic window, as EnsureMagicWidget does in world (the test has no bridge). */
	static void SetMagicWidget(UAcMagicDomain& Domain, UAcMagicWidget* Widget)
	{
		Domain.MagicWidget = Widget;
	}

	/** Replace the model's spells and effects, as a bridge snapshot does (OnMagicChanged fires). */
	static void SetMagic(UAcMagicModel& Model, TArray<FAcMagicSpellValue> Spells,
		TArray<FAcMagicEffectValue> Effects = TArray<FAcMagicEffectValue>())
	{
		Model.ReplaceSnapshot(0x50000001u, static_cast<uint64>(Model.GetGeneration() + 1), MoveTemp(Spells),
			MoveTemp(Effects), 0.0);
	}

	/** As SetMagic, with the effects' countdowns taken AgeSeconds ago, or the effects not loaded yet. */
	static void SetMagicAged(UAcMagicModel& Model, TArray<FAcMagicSpellValue> Spells, TArray<FAcMagicEffectValue> Effects,
		double AgeSeconds, bool bEffectsAvailable = true)
	{
		Model.ReplaceSnapshot(0x50000001u, static_cast<uint64>(Model.GetGeneration() + 1), MoveTemp(Spells),
			MoveTemp(Effects), AgeSeconds, bEffectsAvailable);
	}

	/** The countdowns' basis moves AgeSeconds before now, with no broadcast, as the Magic domain's ageing does. */
	static void RebaseMagicCountdowns(UAcMagicModel& Model, double AgeSeconds) { Model.RebaseEffectCountdowns(AgeSeconds); }

	/** #10576: the mod API's player over these models, as Initialize binds it; with no bridge it has no activity. */
	static UAcUiPlayer* MakeUiPlayer(UAcMagicModel* Magic, UAcCharacterModel* Character, UAcUiInventoryModel* Inventory)
	{
		UAcUiPlayer* Player = NewObject<UAcUiPlayer>(GetTransientPackage());
		Player->Bind(Magic, Character, Inventory);
		return Player;
	}

	/** A frame in the world (the models' part of TickDomain) or out of it. */
	static void TickUiPlayer(UAcUiPlayer& Player, bool bInWorld)
	{
		if (bInWorld)
		{
			Player.Refresh();
		}
		else
		{
			Player.Clear();
		}
	}

	/** A frame's activity and the client's casts (null when it tells none), as TickDomain hands them on. */
	static void ApplyUiPlayerActivity(UAcUiPlayer& Player, const FAcUiPlayerActivity& Activity,
		const FAcNativeCastSnapshot* Casts)
	{
		Player.ApplyActivity(Activity, Casts);
	}

	/** Apply a decoded bridge snapshot through the domain, as its tick does (ClientNowSeconds: the frame's clock). */
	static void ApplyMagicSnapshot(UAcMagicDomain& Domain, const FAcMagicSnapshotState& Snapshot,
		TOptional<double> ClientNowSeconds = TOptional<double>())
	{
		Domain.ApplySnapshot(Snapshot, ClientNowSeconds);
	}

	/** A later frame's client clock reaching the domain with no new Magic snapshot, as its tick does. */
	static void AgeMagicEffects(UAcMagicDomain& Domain, double ClientNowSeconds)
	{
		Domain.AgeUnagedEffects(ClientNowSeconds);
	}

	/** Mark the model unavailable with the player-facing reason. */
	static void SetSpellSource(UAcMagicModel& Model, TFunction<bool(int64, FAcMagicSpellValue&)> Source)
	{
		Model.SetSpellSource(MoveTemp(Source));
	}

	static void SetMagicUnavailable(UAcMagicModel& Model, const FString& Message)
	{
		Model.SetUnavailable(Message);
	}

	static void SetMagicDurationDisplay(UAcMagicModel& Model, bool bDisplay)
	{
		Model.SetDisplayEffectDurations(bDisplay);
	}

	/** A Journal domain holding an empty model, never initialized against a bridge (its page store is not writable). */
	static UAcJournalDomain* MakeJournalDomain()
	{
		UAcJournalDomain* Domain = NewObject<UAcJournalDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcJournalModel>(Domain);
		return Domain;
	}

	/** Replace the contracts, as a complete bridge snapshot of the next generation does (OnJournalChanged fires). */
	static void SetJournalContracts(UAcJournalModel& Model, TArray<FAcContractValue> Contracts)
	{
		Model.ReplaceContracts(0x50000001u, 1u, 1u, static_cast<uint64>(Model.GetGeneration() + 1), true, false,
			MoveTemp(Contracts), 0.0);
	}

	/** Apply a decoded bridge journal snapshot through the domain, as its tick does (ClientNowSeconds: the frame's clock). */
	static void ApplyJournalSnapshot(UAcJournalDomain& Domain, const FAcJournalSnapshotState& Snapshot,
		TOptional<double> ClientNowSeconds = TOptional<double>())
	{
		Domain.ApplySnapshot(Snapshot, ClientNowSeconds);
	}

	/** The tick's player and validity checks before publishing journal rows. */
	static void ReceiveJournalSnapshot(UAcJournalDomain& Domain, const FAcJournalSnapshotState& Snapshot,
		uint32 PlayerIid)
	{
		Domain.ReceiveSnapshot(Snapshot, PlayerIid, TOptional<double>());
	}

	/** #5403: Abandon on the native session, sent through Send, at NowSeconds; then the tick's timeout at a later time. */
	static bool SubmitNativeAbandon(UAcJournalDomain& Domain, int64 ContractId, TFunctionRef<bool(uint32, uint32)> Send,
		double NowSeconds)
	{
		return Domain.SubmitNativeAbandon(ContractId, Send, NowSeconds);
	}
	static void ExpireNativeAbandon(UAcJournalDomain& Domain, double NowSeconds)
	{
		Domain.ExpireNativeAbandon(NowSeconds);
	}

	/** A later frame's client clock reaching the domain with no new journal snapshot, as its tick does. */
	static void AgeJournalContracts(UAcJournalDomain& Domain, double ClientNowSeconds)
	{
		Domain.AgeUnagedContracts(ClientNowSeconds);
	}

	/** Mark the contracts unavailable with the game's reason (OnJournalChanged fires on a change). */
	static void SetJournalUnavailable(UAcJournalModel& Model, const FString& Message)
	{
		Model.SetUnavailable(Message);
	}

	/**
	 * Give the domain a writable page store at Path (a scratch file) for PlayerIid, holding Pages on
	 * page 1, as LoadPages does for a character, and publish them: the window's edits then save.
	 */
	static void SetJournalWritablePages(UAcJournalDomain& Domain, const FString& Path, uint32 PlayerIid,
		TArray<FAcJournalPageValue> Pages)
	{
		Domain.PageStore.JournalPath = Path;
		Domain.PageStore.LoadedPlayerIid = PlayerIid;
		Domain.PageStore.bWritable = true;
		Domain.LastPlayerIid = PlayerIid;
		Domain.Pages = MoveTemp(Pages);
		Domain.CurrentPageNumber = 1;
		Domain.PageStatus.Reset();
		Domain.PublishPages();
	}

	/**
	 * Load PlayerIid's pages as the domain does when the character appears in-world (the page store
	 * reads the session's account scope, which a test points at a scratch token), and publish them.
	 */
	static void LoadJournalPages(UAcJournalDomain& Domain, uint32 PlayerIid)
	{
		Domain.LastPlayerIid = PlayerIid;
		Domain.LoadPages(PlayerIid);
	}

	/** Replace the pages the model shows, as the domain publishes them (OnJournalChanged fires). */
	static void SetJournalPages(UAcJournalModel& Model, TArray<FAcJournalPageValue> Pages, int32 CurrentPage,
		bool bWritable, const FString& StatusMessage = FString())
	{
		Model.ReplacePages(0x50000001u, MoveTemp(Pages), CurrentPage, bWritable, StatusMessage);
	}

	/** A Social domain holding an empty model, never initialized against a bridge. */
	static UAcSocialDomain* MakeSocialDomain()
	{
		UAcSocialDomain* Domain = NewObject<UAcSocialDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcSocialModel>(Domain);
		// Its actions reach the domain, which sends nothing without a bridge (or SetSocialSurfaces' Submit).
		Domain->Model->OwnerDomain = Domain;
		return Domain;
	}

	/**
	 * Replace the fellowship, as a bridge snapshot of the next generation does: PlayerIid is in it,
	 * LeaderIid leads it, and an empty Name means no fellowship (OnSocialChanged fires).
	 */
	static void SetSocialFellowship(UAcSocialModel& Model, uint32 PlayerIid, uint32 LeaderIid, const FString& Name,
		TArray<FAcFellowshipMemberValue> Members, const FString& InviterName = FString(), uint32 Flags = 0u)
	{
		Model.ReplaceSnapshot(1u, 1u, static_cast<uint64>(Model.GetGeneration() + 1), PlayerIid, LeaderIid, Flags,
			!Name.IsEmpty(), Name, !InviterName.IsEmpty(), InviterName.IsEmpty() ? 0u : 0x51u, InviterName,
			MoveTemp(Members));
	}

	/**
	 * Replace PlayerIid's allegiance, sworn to Patron under Monarch (an ObjectId of 0: none), with
	 * Vassals; an empty Name is no allegiance, and a SwearerName is a player waiting to swear to
	 * PlayerIid.
	 */
	static void SetSocialAllegiance(UAcSocialModel& Model, uint32 PlayerIid, const FString& Name,
		const FAcAllegianceMemberValue& Monarch, const FAcAllegianceMemberValue& Patron,
		TArray<FAcAllegianceMemberValue> Vassals, const FString& SwearerName = FString())
	{
		FAcAllegianceMemberValue Self;
		Self.ObjectId = PlayerIid;
		Self.Name = TEXT("Test Player");
		Self.Title = TEXT("Knight");
		const uint32 Followers = static_cast<uint32>(Vassals.Num());
		Model.ReplaceAllegianceSnapshot(1u, 1u, static_cast<uint64>(Model.GetAllegianceGeneration() + 1), PlayerIid,
			3u, Followers + 3u, Followers, static_cast<uint32>(Monarch.ObjectId), static_cast<uint32>(Patron.ObjectId),
			!Name.IsEmpty(), Name, Self, Monarch, Patron, !SwearerName.IsEmpty(), SwearerName.IsEmpty() ? 0u : 0x51u,
			SwearerName, MoveTemp(Vassals));
	}

	/** Mark the chosen Social families not available, as a refused or missing snapshot does (the domain's text). */
	static void SetSocialUnavailable(UAcSocialModel& Model, bool bFellowship, bool bAllegiance, bool bFriends,
		bool bSquelch)
	{
		if (bFellowship) Model.SetFellowshipUnavailable(TEXT("Your fellowship is not available right now."));
		if (bAllegiance) Model.SetAllegianceUnavailable(TEXT("Your allegiance is not available right now."));
		if (bFriends) Model.SetFriendsUnavailable(TEXT("Your friends are not available right now."));
		if (bSquelch) Model.SetSquelchUnavailable(TEXT("Your squelches are not available right now."));
	}

	/**
	 * #2414: the Social domain's surfaces and outputs without a bridge: its window and HUD invitation prompt
	 * (either may be null), where a refusal is said centre-screen, and what takes a request in place of the
	 * bridge's writer.
	 */
	static void SetSocialSurfaces(UAcSocialDomain& Domain, UAcSocialWidget* Social, UAcSocialRequestWidget* Prompt,
		UAcNotificationsDomain* Notifications, TFunction<bool(const FAcSocialOperationRequest&)> Submit,
		UAcSocialRequestWidget* AllegiancePrompt = nullptr)
	{
		Domain.SocialWidget = Social;
		Domain.InvitePrompt = Prompt;
		Domain.AllegiancePrompt = AllegiancePrompt;
		Domain.Notifications = Notifications;
		Domain.SubmitForTesting = MoveTemp(Submit);
	}

	/** #2401: what takes a world selection (SelectFellow) in place of the bridge's writer. */
	static void SetSocialSelect(UAcSocialDomain& Domain, TFunction<void(uint32)> Select)
	{
		Domain.SelectForTesting = MoveTemp(Select);
	}

	/** #2414: show or hide the HUD invitation prompt as an in-world tick does. */
	static void RefreshSocialInvitePrompt(UAcSocialDomain& Domain)
	{
		Domain.RefreshInvitePrompt(true);
	}

	/** #2414: the bridge's answer to the request in flight, as its result slot carries it. */
	static void FinishSocialOperation(UAcSocialDomain& Domain, uint32 Operation, uint32 Value, uint32 TerminalState,
		uint32 ErrorCode, uint32 ServerError = 0u)
	{
		FAcSocialOperationResultState Result;
		Result.RequestId = Domain.PendingRequestId;
		Result.RequestSeq = Domain.PendingRequestSeq;
		Result.Operation = Operation;
		Result.Value = Value;
		Result.TerminalState = TerminalState;
		Result.ErrorCode = ErrorCode;
		Result.ServerError = ServerError;
		Domain.ProcessOperationResult(Result);
	}

	/** #9647: a native session's published status, as a native tick at Now takes it and then checks deadlines. */
	static void TickNativeSocialStatus(UAcSocialDomain& Domain, const FAcNativeSocialSnapshot& Snapshot, double Now)
	{
		Domain.ApplyNativeOperationStatus(Snapshot, Now);
		Domain.ExpireOperationState(Now);
	}

	/** #2455: the recruit or swear target's name as the world selection gave it when the request went. */
	static void SetSocialPendingTargetName(UAcSocialDomain& Domain, const FString& Name)
	{
		Domain.PendingTargetName = Name;
	}

	/** Set the Social operation's state and message, as the domain does for an action (OnSocialChanged fires). */
	static void SetSocialOperation(UAcSocialModel& Model, EAcSocialOperationStatus Status, const FString& Message)
	{
		Model.SetOperationState(Status, Message);
	}

	/** Replace the friends list, as a bridge snapshot does (OnSocialChanged fires). */
	static void SetSocialFriends(UAcSocialModel& Model, uint32 PlayerIid, TArray<FAcFriendValue> Friends)
	{
		Model.ReplaceFriendsSnapshot(1u, 1u, static_cast<uint64>(Model.GetFriendsGeneration() + 1), PlayerIid,
			MoveTemp(Friends));
	}

	/** Replace the squelch list, as a bridge snapshot does (OnSocialChanged fires). */
	static void SetSocialSquelches(UAcSocialModel& Model, uint32 PlayerIid, TArray<FAcSquelchValue> Entries)
	{
		Model.ReplaceSquelchSnapshot(1u, 1u, static_cast<uint64>(Model.GetSquelchGeneration() + 1), PlayerIid,
			MoveTemp(Entries));
	}

	/** A character domain holding an empty model, never initialized against a bridge (no title or housing model). */
	static UAcCharacterDomain* MakeCharacterDomain()
	{
		UAcCharacterDomain* Domain = NewObject<UAcCharacterDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcCharacterModel>(Domain);
		Domain->Model->OwnerDomain = Domain;
		return Domain;
	}

	/** Give a test domain its operation controller and already-presented sheet, without a bridge. */
	static void BindCharacterSheet(UAcCharacterDomain& Domain, UAcCharacterSheetWidget& Sheet)
	{
		if (Domain.OperationController == nullptr)
		{
			Domain.OperationController = NewObject<UAcCharacterOperationController>(&Domain);
			Domain.OperationController->Initialize(Domain);
		}
		Domain.CharacterSheetWidget = &Sheet;
	}

	static void ApplyCharacterSnapshot(UAcCharacterDomain& Domain, const FAcCharacterSnapshotState& Snapshot,
		const FAcCharacterBuffSplitState& Split)
	{
		if (!Domain.OperationController)
		{
			Domain.OperationController = NewObject<UAcCharacterOperationController>(&Domain);
			Domain.OperationController->Initialize(Domain);
		}
		Domain.ApplySnapshot(Snapshot);
		Domain.Model->ApplyBuffSplit(Split);
	}

	/** Where Domain says what came of a raise or a train (#2533), as Initialize finds it on a bridge. */
	static void SetCharacterNotifications(UAcCharacterDomain& Domain, UAcNotificationsDomain* Notifications)
	{
		Domain.Notifications = Notifications;
	}

	/**
	 * Put a raise of Target's TargetId in flight on Domain's controller as RequestRaise does once the request is
	 * out (its identity: request seq 7 under the model's epochs and player), or with bTrain the skill's train; returns that identity's
	 * operation.
	 */
	static uint32 BeginCharacterRaise(UAcCharacterDomain& Domain, EAcCharacterAdvancementTarget Target, int32 TargetId,
		bool bTrain = false)
	{
		if (!Domain.OperationController)
		{
			Domain.OperationController = NewObject<UAcCharacterOperationController>(&Domain);
			Domain.OperationController->Initialize(Domain);
		}
		const UAcCharacterModel& Model = *Domain.Model;
		FAcCharacterPendingOperation Operation;
		Operation.bActive = true;
		Operation.RequestId = 0x2533u;
		Operation.RequestSeq = 7u;
		Operation.BridgeEpoch = Model.BridgeEpoch;
		Operation.PlayerEpoch = Model.PlayerEpoch;
		Operation.PlayerIid = Model.PlayerIid;
		Operation.SubmittedGeneration = static_cast<uint64>(Model.Generation);
		Operation.Operation = bTrain ? AC_CHARACTER_OPERATION_TRAIN_SKILL
			: Target == EAcCharacterAdvancementTarget::Skill ? AC_CHARACTER_OPERATION_RAISE_SKILL_1
			: Target == EAcCharacterAdvancementTarget::Vital ? AC_CHARACTER_OPERATION_RAISE_VITAL_1
			: AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1;
		Operation.Target = Target;
		Operation.TargetId = static_cast<uint32>(TargetId);
		// The quote RequestRaise records: the target's value and investment, and its +1 cost.
		if (Target == EAcCharacterAdvancementTarget::Skill)
		{
			FAcCharacterSkillValue Value;
			if (Model.FindSkill(TargetId, Value))
			{
				Operation.AdvancementClass = static_cast<uint32>(Value.AdvancementClass);
				Operation.BeforeValue = static_cast<uint32>(Value.BaseValue);
				Operation.BeforeInvestedXp = static_cast<uint64>(Value.InvestedXp);
				Operation.ExactCost = static_cast<uint64>(Value.CostToRaise1);
			}
		}
		else
		{
			FAcCharacterStatValue Value;
			if (Target == EAcCharacterAdvancementTarget::Vital ? Model.FindVital(TargetId, Value)
				: Model.FindPrimary(TargetId, Value))
			{
				Operation.BeforeValue = static_cast<uint32>(Value.BaseValue);
				Operation.BeforeInvestedXp = static_cast<uint64>(Value.InvestedXp);
				Operation.ExactCost = static_cast<uint64>(Value.CostToRaise1);
			}
		}
		Domain.OperationController->BeginPendingOperation(Operation);
		return Operation.Operation;
	}

	/** Fold the model's current values into a pending or paused raise, as a newly applied snapshot does. */
	static void ReconcileCharacterOperation(UAcCharacterDomain& Domain)
	{
		Domain.OperationController->ReconcileLocalOperation();
	}

	/** A frame once a paused raise's bounded pause has run out (the expiry is moved to now). */
	static void TickPastCharacterQuarantine(UAcCharacterDomain& Domain)
	{
		Domain.OperationController->QuarantinedOperation.QuarantineExpiresAtSeconds = 0.0;
		Domain.OperationController->TickExpireQuarantine();
	}

	/** A frame before a paused raise's bounded pause has run out. */
	static void TickCharacterQuarantine(UAcCharacterDomain& Domain)
	{
		Domain.OperationController->TickExpireQuarantine();
	}

	/** The game's answer to the raise BeginCharacterRaise put in flight (Terminal and Error: AC_CHARACTER_*). */
	static void AnswerCharacterRaise(UAcCharacterDomain& Domain, uint32 Operation, int32 TargetId, uint32 Terminal,
		uint32 Error)
	{
		const UAcCharacterModel& Model = *Domain.Model;
		FAcCharacterOperationResultState Result;
		Result.RequestSeq = 7u;
		Result.RequestId = 0x2533u;
		Result.SubmittedBridgeEpoch = Model.BridgeEpoch;
		Result.SubmittedPlayerEpoch = Model.PlayerEpoch;
		Result.PlayerIid = Model.PlayerIid;
		Result.Operation = Operation;
		Result.TargetId = static_cast<uint32>(TargetId);
		Result.TerminalState = Terminal;
		Result.ErrorCode = Error;
		Result.ObservedGeneration = static_cast<uint64>(Model.Generation);
		Domain.OperationController->ProcessOperationResult(Result);
	}

	/** The bridge lost, then frames with the world shown or not, as the domain's OnBridgeLost and tick run them. */
	static void LoseCharacterBridge(UAcCharacterDomain& Domain)
	{
		Domain.OperationController->OnBridgeLost();
	}
	static void TickCharacterNotices(UAcCharacterDomain& Domain, bool bInWorld)
	{
		Domain.OperationController->TickNotices(bInWorld);
	}

	/** Plant a training proposal for SkillId; the sheet is not asked (the caller asks it). */
	static bool PlantTrainProposal(UAcCharacterDomain& Domain, UAcCharacterSheetWidget& Sheet, int32 SkillId,
		const FString& SkillName)
	{
		BindCharacterSheet(Domain, Sheet);
		FAcCharacterTrainProposal& Proposal = Domain.OperationController->TrainProposal;
		Proposal = FAcCharacterTrainProposal{};
		Proposal.bActive = true;
		Proposal.SkillId = static_cast<uint32>(SkillId);
		Proposal.ExpiresAtSeconds = FPlatformTime::Seconds() + 30.0;
		Proposal.SkillName = SkillName;
		return true;
	}

	/** Bind a proposal to the model without opening UI or dispatching an operation. */
	static bool PlantCurrentTrainProposal(UAcCharacterDomain& Domain, int32 SkillId, double LifetimeSeconds)
	{
		FAcCharacterSkillValue Skill;
		UAcCharacterModel& Model = *Domain.Model;
		if (!Domain.OperationController || !Model.FindSkill(SkillId, Skill))
		{
			return false;
		}
		FAcCharacterTrainProposal& Proposal = Domain.OperationController->TrainProposal;
		Proposal = FAcCharacterTrainProposal{};
		Proposal.bActive = true;
		Proposal.BridgeEpoch = Model.BridgeEpoch;
		Proposal.PlayerEpoch = Model.PlayerEpoch;
		Proposal.PlayerIid = Model.PlayerIid;
		Proposal.Generation = static_cast<uint64>(Model.Generation);
		Proposal.SkillId = static_cast<uint32>(SkillId);
		Proposal.ExpectedBaseValue = static_cast<uint32>(Skill.BaseValue);
		Proposal.ExpectedEffectiveValue = static_cast<uint32>(Skill.EffectiveValue);
		Proposal.ExpectedAdvancementClass = static_cast<uint32>(Skill.AdvancementClass);
		Proposal.ExactCreditCost = static_cast<uint32>(Skill.TrainCreditCost);
		Proposal.AvailableSkillCredits = static_cast<uint32>(Model.AvailableSkillCredits);
		Proposal.ExpiresAtSeconds = FPlatformTime::Seconds() + LifetimeSeconds;
		Proposal.SkillName = Skill.Name;
		Model.SetOperationState(EAcCharacterOperationStatus::AwaitingConfirmation, FString(), false);
		return true;
	}

	static bool IsCurrentTrainProposal(const UAcCharacterDomain& Domain, FString& OutReason)
	{
		return Domain.OperationController && Domain.OperationController->IsTrainProposalCurrent(OutReason);
	}

	/** End Domain's training proposal as the game does (it expired, the character changed), with Message. */
	static void CancelTrainProposal(UAcCharacterDomain& Domain, const FString& Message)
	{
		Domain.CancelTrainProposal(Message);
	}

	/** Set the advancement's state and footer message, as the operation controller does. */
	static void SetCharacterOperation(UAcCharacterModel& Model, EAcCharacterOperationStatus Status,
		const FString& Message)
	{
		Model.SetOperationState(Status, Message, false);
	}

	/** Replace the character, as a complete bridge snapshot of the next generation does (OnCharacterChanged fires). */
	static void SetCharacter(UAcCharacterModel& Model, int32 Level, int64 TotalXp, int64 AvailableXp,
		int32 SkillCredits, TArray<FAcCharacterStatValue> Primaries, TArray<FAcCharacterStatValue> Vitals,
		TArray<FAcCharacterSkillValue> Skills, TArray<FAcCharacterAugmentationValue> Augmentations,
		const TArray<int64>& LevelThresholds, const FAcCharacterVitae& Vitae = FAcCharacterVitae())
	{
		Model.ReplaceSnapshot(true, 1u, 1u, 0x50000001u, static_cast<uint64>(Model.GetGeneration() + 1),
			static_cast<uint64>(TotalXp), static_cast<uint64>(AvailableXp), static_cast<uint32>(Level),
			static_cast<uint32>(SkillCredits), MoveTemp(Primaries), MoveTemp(Vitals), MoveTemp(Skills),
			MoveTemp(Augmentations), LevelThresholds, Vitae);
	}

	/** #8324/#8747: the luminance totals and aura ranks the next SetCharacter carries (the domain sets them before each snapshot). */
	static void SetLuminance(UAcCharacterModel& Model, int64 Available, int64 Maximum,
		const FAcLuminanceAuraProperties& Auras = FAcLuminanceAuraProperties())
	{
		Model.SetLuminance(Available, Maximum, Auras);
	}

	/**
	 * Attach a v107 helpful/harmful split (#1926), as the domain does each tick: it applies only when
	 * Split's player and generation match the snapshot the model holds.
	 */
	static void ApplyBuffSplit(UAcCharacterModel& Model, const FAcCharacterBuffSplitState& Split)
	{
		Model.ApplyBuffSplit(Split);
	}

	/** Replace the earned titles, CurrentTitleId the one displayed (OnTitlesChanged fires). */
	static void SetTitles(UAcTitleModel& Model, int32 CurrentTitleId, TArray<FAcTitleValue> Titles,
		bool bCatalogValid = true)
	{
		Model.ReplaceSnapshot(1u, 1u, 0x50000001u, static_cast<uint64>(Model.GetGeneration() + 1),
			static_cast<uint32>(CurrentTitleId), MoveTemp(Titles), bCatalogValid);
	}

	/** A title domain holding an empty model, never initialized against a bridge; Notifications is where it speaks. */
	static UAcTitleDomain* MakeTitleDomain(UAcNotificationsDomain* Notifications)
	{
		UAcTitleDomain* Domain = NewObject<UAcTitleDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcTitleModel>(Domain);
		Domain->Model->OwnerDomain = Domain;
		Domain->Notifications = Notifications;
		return Domain;
	}

	/** Put a title change in flight on Domain, as SelectTitle does once the request is out. */
	static void BeginTitleChange(UAcTitleDomain& Domain)
	{
		Domain.bPending = true;
		Domain.PendingRequestSeq = 7u;
		Domain.PendingRequestId = 0x2550u;
		Domain.SetOperationState(EAcTitleOperationStatus::Pending, FString());
	}

	/** The game's answer to the change BeginTitleChange put in flight (Terminal and Error: AC_TITLE_*). */
	static void AnswerTitleChange(UAcTitleDomain& Domain, uint32 Terminal, uint32 Error)
	{
		Domain.AnswerPending(Terminal, Error);
	}

	/** The bridge lost, then a frame with the world shown or not, as the domain's OnBridgeLost and tick run them. */
	static void LoseTitleBridge(UAcTitleDomain& Domain)
	{
		Domain.OnBridgeLost();
	}
	static void TickTitleNotices(UAcTitleDomain& Domain, bool bInWorld)
	{
		Domain.TickNotices(bInWorld);
	}

	/**
	 * Replace the housing snapshot (bHasHouse: the player owns HouseType in CellId), as the bridge
	 * publishes it (OnHousingChanged fires).
	 */
	static void SetHousing(UAcHousingModel& Model, bool bHasHouse, int32 HouseType, uint32 CellId,
		uint32 HookVisibility, TArray<FAcHousingPaymentValue> Purchase, TArray<FAcHousingPaymentValue> Maintenance)
	{
		Model.ReplaceSnapshot(1u, 1u, 0x50000001u, static_cast<uint64>(Model.GetGeneration() + 1), bHasHouse,
			1700000000u, 1700086400u, static_cast<uint32>(HouseType), 0u, CellId, FVector(12.5, 34.25, 6.0),
			HookVisibility, 1u, MoveTemp(Purchase), MoveTemp(Maintenance));
	}

	/** Replace the property's access record and named guests (OnHousingChanged fires). */
	static void SetHousingAccess(UAcHousingModel& Model, bool bOpenHouse, bool bAllegianceGuest,
		bool bAllegianceStorage, TArray<FAcHousingGuestValue> Guests)
	{
		Model.ReplaceAccess(1u, 1u, 0x50000001u, static_cast<uint64>(Model.GetAccessGeneration() + 1), bOpenHouse,
			bAllegianceGuest, bAllegianceStorage, MoveTemp(Guests));
	}

	/** A Crafting domain holding an empty model, never initialized against a bridge. */
	static UAcCraftingDomain* MakeCraftingDomain()
	{
		UAcCraftingDomain* Domain = NewObject<UAcCraftingDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcCraftingModel>(Domain);
		return Domain;
	}

	/** An open UST salvage session (OnCraftingChanged fires), so the Crafting panel shows. */
	static void SetCraftingSession(UAcCraftingModel& Model, bool bStagingOnly = false)
	{
		Model.ReplaceSession(1u, 1u, 0x50000001u, 7u, 0x80000001u, true, bStagingOnly);
	}

	/** Stage from Inventory's model (and its item art) in place of the bridge's. */
	static void SetCraftingInventory(UAcCraftingDomain& Domain, UAcInventoryDomain& Inventory)
	{
		Domain.TestInventoryDomain = &Inventory;
	}

	/** The bridge's session as ApplySession takes it: open, on the test's Ust, at Generation (a new one each Ust use). */
	static void ApplyCraftingSession(UAcCraftingDomain& Domain, uint32 Generation)
	{
		FAcCraftingSessionState Session;
		Session.bValid = true;
		Session.bOpen = true;
		Session.bHooksInstalled = true;
		Session.bStagingOnly = false;
		Session.bMutationReady = true;
		Session.BridgeEpoch = 1u;
		Session.PlayerEpoch = 1u;
		Session.PlayerIid = 0x50000001u;
		Session.ToolIid = 0x80000001u;
		Session.SessionGeneration = Generation;
		Domain.ApplySession(Session);
	}

	/** A salvage of the staged items in flight over the test Inventory's pack, through SubmitSalvage's own bookkeeping. */
	static void SetCraftingPending(UAcCraftingDomain& Domain)
	{
		if (const UAcUiInventoryModel* Inventory = Domain.GetInventoryModel())
		{
			Domain.BeginOperation(Domain.MakeOperationRequest(*Inventory), *Inventory);
		}
	}

	/** The server left the salvage in flight unanswered past its timeout; its late answer may still come. */
	static void TimeOutCrafting(UAcCraftingDomain& Domain)
	{
		FAcCraftingOperationResultState Result;
		Result.RequestId = Domain.PendingRequestId;
		Result.SubmittedBridgeEpoch = Domain.OperationBridgeEpoch;
		Result.SubmittedPlayerEpoch = Domain.OperationPlayerEpoch;
		Result.TerminalState = AC_CRAFTING_TERMINAL_INDETERMINATE;
		Result.ErrorCode = AC_CRAFTING_ERROR_TIMEOUT;
		Domain.ApplyOperationResult(Result);
	}

	/** The salvage in flight over, Summary its result: the domain's own settle. */
	static void SettleCrafting(UAcCraftingDomain& Domain, const FString& Summary)
	{
		Domain.SettleSalvage(Summary, EAcUiTone::Normal);
	}

	/** The summary a success of Salvaged items (Unsuitable left out) with Materials reads. */
	static FText FormatSalvageSummary(int32 Salvaged, int32 Unsuitable, const TArray<AcCraftingResultRow>& Materials)
	{
		return UAcCraftingDomain::FormatSalvageSummary(Salvaged, Unsuitable, Materials);
	}

	/**
	 * A salvage of ItemCount items the game says succeeded with Materials, as SubmitSalvage and the bridge's result
	 * leave it: submitted over the test Inventory's current pack (its bags the baseline), then answered. The window
	 * then waits for the salvage to reach the pack (TickCraftingReconciliation).
	 */
	static void SetCraftingSucceeded(UAcCraftingDomain& Domain, int32 ItemCount, const TArray<AcCraftingResultRow>& Materials)
	{
		UAcUiInventoryModel* Inventory = Domain.GetInventoryModel();
		if (Inventory == nullptr)
		{
			return;
		}
		SetCraftingPending(Domain);
		// The result names how many went; the test may stage none.
		Domain.OperationItemCount = ItemCount;
		FAcCraftingOperationResultState Result;
		Result.RequestId = Domain.PendingRequestId;
		Result.SubmittedBridgeEpoch = Domain.OperationBridgeEpoch;
		Result.SubmittedPlayerEpoch = Domain.OperationPlayerEpoch;
		Result.TerminalState = AC_CRAFTING_TERMINAL_SUCCEEDED;
		Result.Materials = Materials;
		Domain.ApplyOperationResult(Result);
	}

	/** One frame's look at the pack for the salvage's arrival; bPastDeadline first lets its wait run out. */
	static void TickCraftingReconciliation(UAcCraftingDomain& Domain, bool bPastDeadline = false)
	{
		if (bPastDeadline)
		{
			Domain.ReconciliationDeadlineSeconds = 0.0;
		}
		Domain.TryFinishReconciliation();
	}

	/** A Housing domain holding an empty model (its window's context follows it), never initialized against a bridge. */
	static UAcHousingDomain* MakeHousingDomain()
	{
		UAcHousingDomain* Domain = NewObject<UAcHousingDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcHousingModel>(Domain);
		Domain->Model->OnHousingChanged.AddUniqueDynamic(Domain, &UAcHousingDomain::HandleModelChanged);
		return Domain;
	}

	/**
	 * Publish a housing marker's profile (a marker used, OnHousingChanged fires): Generation and BridgeEpoch
	 * key the window's close, OwnerIid 0 is for sale, HouseType 1-4 (4 an apartment), the player 0x50000001.
	 */
	static void SetHousingProfile(UAcHousingModel& Model, uint32 BridgeEpoch, uint64 Generation, bool bActive,
		uint32 OwnerIid, uint32 HouseType, TArray<FAcHousingPaymentValue> Purchase,
		TArray<FAcHousingPaymentValue> Maintenance, uint32 MinLevel = 20u, const FString& OwnerName = FString())
	{
		Model.ReplaceProfile(BridgeEpoch, 1u, 0x50000001u, Generation, bActive, 0x7A100001u, 0x1234u, OwnerIid,
			OwnerName, HouseType, MinLevel, MoveTemp(Purchase), MoveTemp(Maintenance));
	}

	/** Stage from Inventory's model (and its item art) in place of the bridge's. */
	static void SetHousingInventory(UAcHousingDomain& Domain, UAcInventoryDomain& Inventory)
	{
		Domain.TestInventoryDomain = &Inventory;
	}

	/** Decide allegiance-bound Property actions from Social in place of the bridge's Social model. */
	static void SetHousingSubsystem(UAcHousingDomain& Domain, UAcBridgeSubsystem& Subsystem)
	{
		Domain.Subsystem = &Subsystem;
	}
	static void SetHousingSocial(UAcHousingDomain& Domain, UAcSocialModel& Social)
	{
		Domain.TestSocialModel = &Social;
	}

	/** A management action in flight (Name: the player it names), as SubmitManagement leaves it. */
	static void SetHousingManagementPending(UAcHousingDomain& Domain, uint32 Action, const FString& Name)
	{
		Domain.PendingManagementRequestSeq = 1u;
		Domain.PendingManagementRequestId = 0x100000002ull;
		Domain.PendingManagementAction = Action;
		Domain.PendingManagementName = Name;
		Domain.Model->SetOperationState(true, TEXT("Changing access..."));
	}

	/** The bridge's result for the management action in flight, through the domain's own completion. */
	static void CompleteHousingManagement(UAcHousingDomain& Domain, uint32 State, uint32 ErrorCode)
	{
		Domain.CompleteManagement(State, ErrorCode);
	}

	/** The staged payment (Buy or maintenance) in flight, through SubmitAction's own bookkeeping, until the game answers. */
	static void SetHousingPending(UAcHousingDomain& Domain)
	{
		const TArray<int64> Staged = Domain.StagedIids;
		Domain.BeginAction(Domain.GetContextAction(), 1u, Domain.MakeActionRequestId(), Staged);
	}

	/** The game's answer (AC_HOUSING_ACTION_STATE_*) to the payment in flight, through the domain's own settle. */
	static void SettleHousingAction(UAcHousingDomain& Domain, uint32 State)
	{
		Domain.SettleActionResult(State, 0u);
	}

	/** An indeterminate result on the profile shown: another payment waits for the marker, the footer saying so. */
	static void SetHousingRetryBlocked(UAcHousingDomain& Domain, const FText& Status)
	{
		Domain.RetryBlockedProfileGeneration = static_cast<uint64>(Domain.Model->GetProfileGeneration());
		Domain.ContextStatus = Status;
		Domain.ContextStatusTone = EAcUiTone::Warning;
		Domain.Model->SetOperationState(false, Status.ToString());
	}

	/** The bridge's next profile of the marker shown (the marker used again), through the domain's own intake. */
	static void ApplyNextHousingProfile(UAcHousingDomain& Domain)
	{
		const UAcHousingModel& Model = *Domain.Model;
		FAcHousingProfileState Profile;
		Profile.bValid = true;
		Profile.bComplete = true;
		Profile.bActive = true;
		Profile.BridgeEpoch = Model.BridgeEpoch;
		Profile.PlayerEpoch = Model.PlayerEpoch;
		Profile.PlayerIid = Model.PlayerIid;
		Profile.Generation = static_cast<uint64>(Model.GetProfileGeneration() + 1);
		Profile.MarkerIid = static_cast<uint32>(Model.GetMarkerIid());
		Profile.OwnerIid = static_cast<uint32>(Model.GetContextOwnerIid());
		Profile.OwnerName = Model.GetContextOwnerName();
		Profile.HouseType = static_cast<uint32>(Model.GetContextHouseType());
		Profile.MinLevel = static_cast<uint32>(Model.GetMinimumLevel());
		for (const FAcHousingPaymentValue& Value : Model.GetContextPurchaseRequirements())
		{
			FAcHousingPaymentState Payment;
			Payment.Wcid = static_cast<uint32>(Value.Wcid);
			Payment.Required = static_cast<uint32>(Value.Required);
			Payment.Paid = static_cast<uint32>(Value.Paid);
			Payment.Singular = Value.SingularName;
			Payment.Plural = Value.PluralName;
			Profile.Purchase.Add(MoveTemp(Payment));
		}
		Domain.ApplyProfile(Profile);
	}

	/** A pre-world domain holding an empty model, never initialized against a bridge (its requests all refuse). */
	static UAcPreWorldDomain* MakePreWorldDomain()
	{
		UAcPreWorldDomain* Domain = NewObject<UAcPreWorldDomain>(GetTransientPackage());
		Domain->Model = NewObject<UAcPreWorldModel>(Domain);
		return Domain;
	}

	/**
	 * #2248: give the domain a mailbox (Sender: an operation's acceptance; it records the operations sent), and
	 * play its proposal's answer: the terminal read (the operation ends) and acknowledged, then a tick's pumps.
	 */
	static void SetPreWorldOperationSender(UAcPreWorldDomain& Domain, TFunction<bool(uint32)> Sender)
	{
		Domain.TestOperationSender = MoveTemp(Sender);
	}

	static uint32 GetPreWorldPendingOperation(const UAcPreWorldDomain& Domain)
	{
		return Domain.PendingOperation.bActive ? Domain.PendingOperation.Operation : AC_PREWORLD_OPERATION_NONE;
	}

	/** The operation in flight answers (the draft's proposal accepted, else ended) and the next tick pumps. */
	static void AnswerPreWorldOperation(UAcPreWorldDomain& Domain)
	{
		if (Domain.PendingOperation.bActive && Domain.PendingOperation.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
		{
			Domain.CreationDraft.OnApplied(Domain.Model->GetCreationState().Echo);
		}
		Domain.PendingOperation = FAcPreWorldPendingOperation();
		Domain.Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
		Domain.PendingAckPublishedSeq = 0u;
		Domain.PumpCreationDraft(true);
		Domain.PumpQueuedCreationAction();
	}

	/** Whether tearing down a world of WorldType now would close the hidden client (Deinitialize's gate). */
	static bool PreWorldClosesClientOnTeardown(const UAcPreWorldDomain& Domain, EWorldType::Type WorldType)
	{
		return Domain.ShouldCloseClientOnTeardown(WorldType);
	}

	/**
	 * Replace the roster, as a complete bridge snapshot of the next generation does: Mode is an
	 * AC_PREWORLD_MODE_* value and Availability the AC_PREWORLD_AVAILABLE_* actions (OnPreWorldChanged fires).
	 */
	static void SetPreWorldRoster(UAcPreWorldModel& Model, uint32 Mode, uint32 SelectedGid,
		uint32 AllowedCharacters, TArray<FAcPreWorldIdentityValue> Identities, bool bStale = false,
		uint32 Availability = AC_PREWORLD_AVAILABLE_CREATE | AC_PREWORLD_AVAILABLE_DELETE)
	{
		Model.ReplaceSnapshot(1u, static_cast<uint64>(Model.GetGeneration() + 1), Mode, Availability, SelectedGid,
			AllowedCharacters, bStale, MoveTemp(Identities));
	}

	/** Set the connection state and its message, as the domain does when the bridge drops or refuses. */
	static void SetPreWorldTransport(UAcPreWorldModel& Model, bool bConnected, EAcPreWorldPresentationMode Mode,
		const FString& Message, bool bPreserveRoster)
	{
		Model.SetTransportState(bConnected, Mode, Message, bPreserveRoster);
	}

	/** Set the pre-world operation's state and message, as the domain does for a request. */
	static void SetPreWorldOperation(UAcPreWorldModel& Model, EAcPreWorldOperationStatus Status, const FString& Message,
		bool bCreationAnswer = false)
	{
		Model.SetOperationState(Status, Message, bCreationAnswer);
	}

	/** Drive UAcPreWorldDomain::TickNative with an in-flight deletion request id for native presentation tests. */
	static void AttachPreWorldNativeLobby(UAcPreWorldDomain& Domain, UAcLobbyDomain& Lobby)
	{
		Domain.Lobby = &Lobby;
	}
	static void SetPreWorldNativeDeletionRequest(UAcPreWorldDomain& Domain, uint32 RequestId)
	{
		Domain.NativeDeletionRequestId = RequestId;
		Domain.PendingOperation.bActive = RequestId != 0;
		Domain.PendingOperation.Operation = RequestId != 0 ? AC_PREWORLD_OPERATION_DELETE : AC_PREWORLD_OPERATION_NONE;
	}
	static void TickPreWorldNative(UAcPreWorldDomain& Domain, const FAcNativeSessionUpdate& Update)
	{
		Domain.TickNative(&Update, 0.0f);
	}

	/** Replace the creation catalog and the draft it echoes, as the bridge publishes them. */
	/** The skill definitions the pre-world domain's FindSkillDefinition answers with (no Character domain here). */
	static void SetPreWorldSkillDefinitions(UAcPreWorldDomain& Domain, TMap<uint32, FAcCharacterCatalogEntry> Definitions)
	{
		Domain.SkillDefinitionsForTests = MoveTemp(Definitions);
	}
	/** The attributes' names and descriptions its FindAttributeDefinition answers with. */
	static void SetPreWorldAttributeDefinitions(UAcPreWorldDomain& Domain, TMap<uint32, FAcCharacterCatalogEntry> Definitions)
	{
		Domain.AttributeDefinitionsForTests = MoveTemp(Definitions);
	}

	static void SetPreWorldCreation(UAcPreWorldModel& Model, FAcPreWorldCreationCatalogState Catalog,
		FAcPreWorldCreationStateState State)
	{
		Model.ReplaceCreationCatalog(MoveTemp(Catalog));
		Model.ReplaceCreationState(MoveTemp(State));
	}

	/**
	 * Make Map (a NewObject, never Initialized: that loads the real account's markers) an in-world
	 * map with a Ready model and every location filter on (SetOptionsConfigForTesting loads the
	 * player's defaults instead, Settlements off), whose marker store writes
	 * ScratchDir/markers.json. No map pack is loaded, so the surface draws no tiles.
	 */
	static void PrepareMapSubsystem(UMattekarMapSubsystem& Map, const FString& ScratchDir)
	{
		Map.Model = NewObject<UAcMapModel>(&Map);
		Map.Model->SetAvailability(EMattekarMapAvailability::Ready, FText::GetEmpty());
		Map.VisiblePoiCategories = {TEXT("city"), TEXT("outpost"), TEXT("portal_hub"), TEXT("landmark"),
			TEXT("region"), TEXT("lifestone"), TEXT("vendor"), TEXT("dungeon"), TEXT("settlement")};
		Map.MarkerStore.MarkerPath = FPaths::Combine(ScratchDir, TEXT("markers.json"));
		Map.SeenPlacesDirectoryForTesting = FPaths::Combine(ScratchDir, TEXT("SeenPlaces"));
		Map.MarkerStore.bWritable = true;
		Map.bSessionInWorld = true;
		Map.DungeonMaps = NewObject<UAcDungeonMapService>(&Map);
	}

	/** The Map window's per-tick dungeon sync (ADR 0058): the tab comes and goes with the player's area. */
	static void SyncMapDungeon(UAcMapWindow& Window)
	{
		Window.SyncDungeonView();
	}

	/** How many times any marker store has written its current file (markers.json) so far. */
	static int32 MapMarkerPublishes()
	{
		return FAcMapMarkerStore::PublishesForTesting;
	}

	/** Let Map's marker store write its file, or refuse every write as a read-only path does. */
	static void SetMapMarkerStoreWritable(UMattekarMapSubsystem& Map, bool bWritable)
	{
		Map.MarkerStore.bWritable = bWritable;
	}

	/** Reload Map's marker and POI stores from the current test account scope. */
	static void ReloadMapStoresForAccountScope(UMattekarMapSubsystem& Map)
	{
		Map.HandleAccountScopeChanged();
	}

	/**
	 * Point Map's custom locations file at Path (a scratch file; never the account's user_pois.json),
	 * as Load does from the account scope, so ReloadPois reads it.
	 */
	static void SetMapUserPoiPath(UMattekarMapSubsystem& Map, const FString& Path)
	{
		Map.PoiStore.UserPath = Path;
		Map.PoiStore.bUserWritable = true;
	}

	/**
	 * Load the shipped canonical catalog into Map's locations, as Load does, without resolving the
	 * account's custom locations file (Load would read it and refresh its recovery copy).
	 */
	static bool LoadMapCanonicalPois(UMattekarMapSubsystem& Map, FString& OutError)
	{
		if (!Map.PoiStore.LoadCanonical(OutError))
		{
			return false;
		}
		Map.PoiStore.RebuildEffective();
		Map.RebuildPoiFeatures();
		return true;
	}

	/** Make Window the Map's open window, as OpenMap does once it has presented it. */
	static void AttachMapWindow(UMattekarMapSubsystem& Map, UAcMapWindow& Window)
	{
		Map.MapWindow = &Window;
		Map.bOpenRequested = true;
	}

	/** Point Domain at Map, as Initialize does from the game instance (its hooks then reach it). */
	static void SetMapDomainSubsystem(UAcMapDomain& Domain, UMattekarMapSubsystem& Map)
	{
		Domain.MapSubsystem = &Map;
	}

	/** Set the map pack's state, as loading it does (OnChanged fires). */
	static void SetMapAvailability(UAcMapModel& Model, EMattekarMapAvailability Kind)
	{
		Model.SetAvailability(Kind, FText::GetEmpty());
	}

	/** Let go of the Map's pinned location or marker (creating a marker pins it), so a hover shows. */
	static void ClearMapPin(UMattekarMapSubsystem& Map)
	{
		Map.PinnedPoiId.Reset();
	}

	/** The size the Map's first open seeds, in layout units, for a viewport of Pixels at Scale. */
	static FVector2D MapFirstOpenSize(const FVector2D& Pixels, float Scale)
	{
		return UAcMapWindow::ComputeFirstOpenSize(Pixels, Scale);
	}

	/** Show the player at the map's centre, or not (inside a building when bEnclosed), as the bridge does. */
	static void SetMapPlayer(UAcMapModel& Model, bool bAvailable, bool bEnclosed = false)
	{
		if (bAvailable)
		{
			Model.SetPlayerPosition(true, FVector2D(0.5, 0.5), 0.0, 0.0, true, 0x50000001u);
		}
		else
		{
			Model.SetPlayerPositionUnavailable(bEnclosed ? EMattekarMapPlayerPositionState::EnclosedInterior
				: EMattekarMapPlayerPositionState::Unavailable);
		}
	}

	/** #10580: drive UAcUiNearby directly in automation tests without a live session. */
	static void IngestNativeNearby(UAcUiNearby& Nearby, TConstArrayView<FAcNativeNearbyObject> Objects,
		float HeadingDegrees = 0.0f)
	{
		Nearby.IngestNativeObjects(Objects, HeadingDegrees);
	}

	static void ClearNearby(UAcUiNearby& Nearby, bool bBroadcast = true)
	{
		Nearby.Clear(bBroadcast);
	}

	static bool IsNearbyModWanted(UAcUiNearby& Nearby, double Now)
	{
		return Nearby.IsModWanted(Now);
	}

	static bool HasNearbyLiveBoundListener(UAcUiNearby& Nearby)
	{
		return Nearby.HasLiveBoundListener();
	}

	static void SetNearbyPollLease(UAcUiNearby& Nearby, double UntilSeconds)
	{
		Nearby.ModPollLeaseUntilSeconds = UntilSeconds;
	}

	static double GetNearbyConsumerGatherDue(const UAcUiNearby& Nearby)
	{
		return Nearby.ConsumerGatherDueSeconds;
	}

	static void BindNearbySubsystem(UAcUiNearby& Nearby, UAcBridgeSubsystem* Subsystem)
	{
		Nearby.Subsystem = Subsystem;
	}

	static bool ObserveNearbyWorldEdge(UAcUiNearby& Nearby, uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport,
		bool bTeleportActive, uint32 TeleportSeq, uint32 NativeTeleportSeq)
	{
		return Nearby.ObserveWorldEdge(BridgeEpoch, PlayerIid, bHaveTeleport, bTeleportActive, TeleportSeq,
			NativeTeleportSeq);
	}

	static void SeedNearbyFrameCache(UAcUiNearby& Nearby, uint64 FrameIndex, uint32 PlayerCellId, uint32 ObjectId,
		uint32 SlotIndex)
	{
		Nearby.CachedFrameIndex = FrameIndex;
		Nearby.CachedPlayerCellId = PlayerCellId;
		Nearby.FrameIndexByIid.Reset();
		Nearby.FrameIndexByIid.Add(ObjectId, SlotIndex);
	}

	static bool IsNearbyFrameCacheValid(const UAcUiNearby& Nearby)
	{
		return Nearby.CachedFrameIndex != MAX_uint64 || Nearby.CachedPlayerCellId != 0 ||
			!Nearby.FrameIndexByIid.IsEmpty();
	}

	static bool ResolveNearbyPoseInFrame(const AcBridgeFrame& Frame, uint32 ObjectId,
		const TMap<uint32, uint32>& IndexByIid, uint32 PlayerCellId, const FVector3f& PlayerOrigin,
		const FQuat4f& PlayerRotation, bool bHasInstance, uint16 Instance,
		const TMap<uint32, uint16>* ObjectInstances, FVector& OutRelative, float& OutDistance)
	{
		return UAcUiNearby::ResolvePoseInFrame(Frame, ObjectId, IndexByIid, PlayerCellId, PlayerOrigin, PlayerRotation,
			bHasInstance, Instance, ObjectInstances, OutRelative, OutDistance);
	}

	/** #10581: drive UAcUiChat directly in automation tests without a live session. */
	static UAcUiChat* MakeUiChat(UAcUiModel* Model, UAcChatDomain* ChatDomain, bool bInWorld = true)
	{
		UAcUiChat* Chat = NewObject<UAcUiChat>(GetTransientPackage());
		Chat->Bind(Model, ChatDomain);
		Chat->bLoaded = bInWorld;
		return Chat;
	}

	static void SetUiChatLoaded(UAcUiChat& Chat, bool bLoaded)
	{
		if (bLoaded)
		{
			Chat.bLoaded = true;
		}
		else
		{
			Chat.Clear(true);
		}
	}

	static void SetUiChatClock(UAcUiChat& Chat, TFunction<double()> Clock)
	{
		Chat.ClockForTesting = MoveTemp(Clock);
		Chat.GlobalLastRefillSeconds = Chat.NowSeconds();
	}

	static void SimulateUiChatBridgeLost(UAcUiChat& Chat)
	{
		Chat.OnBridgeLost();
	}

	static bool SubmitChatWidgetDraft(UAcChatWidget& Widget, UEditableTextBox& Entry, const FString& Draft)
	{
		return Widget.SubmitChatEntry(Entry, FText::FromString(Draft));
	}

	static UEditableTextBox* GetChatWidgetEntry(const UAcChatWidget& Widget)
	{
		return Widget.ChatEntry;
	}

	static UAcUiAppraisals* MakeUiAppraisals(UAcUiModel* UiModel, UAcUiInventoryModel* Inventory = nullptr,
		UAcMagicModel* Magic = nullptr, UAcCharacterModel* Character = nullptr)
	{
		UAcUiAppraisals* Appraisal = NewObject<UAcUiAppraisals>(GetTransientPackage());
		Appraisal->Bind(UiModel, Inventory, Magic, Character);
		return Appraisal;
	}

	static void SetUiAppraisalTestTransport(UAcUiAppraisals& Appraisal,
		TFunction<EAcNativeGameplayResult(uint32)> SendModAppraise,
		TFunction<bool(uint32)> IsObjectKnown = {},
		TFunction<bool()> HasSpacing = {},
		TFunction<EAcNativeAppraisalDispatch(uint32, double, double&)> GetDispatch = {},
		TFunction<TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe>(uint32)> FindNativeAppraisal = {})
	{
		Appraisal.TestTransport = MakeUnique<UAcUiAppraisals::FTestTransport>();
		Appraisal.TestTransport->SendModAppraise = MoveTemp(SendModAppraise);
		Appraisal.TestTransport->IsObjectKnown = MoveTemp(IsObjectKnown);
		Appraisal.TestTransport->HasSpacing = MoveTemp(HasSpacing);
		Appraisal.TestTransport->GetDispatch = MoveTemp(GetDispatch);
		Appraisal.TestTransport->FindNativeAppraisal = MoveTemp(FindNativeAppraisal);
	}

	static void StepUiAppraisal(UAcUiAppraisals& Appraisal, double Now, bool bInWorld = true,
		uint32 BridgeEpoch = 1u, int64 PlayerIid = 1001, bool bHaveTeleport = false, bool bTeleportActive = false,
		uint32 TeleportSeq = 0u, uint32 NativeTeleportSeq = 0u)
	{
		Appraisal.Step(Now, bInWorld, BridgeEpoch, PlayerIid, bHaveTeleport, bTeleportActive, TeleportSeq,
			NativeTeleportSeq);
	}

	static void NotifyUiAppraisalPlayerExamine(UAcUiAppraisals& Appraisal, uint32 ObjectId, double Now)
	{
		Appraisal.HandleExamineRequestedAt(ObjectId, Now);
	}

	static void SetInventoryItemDetailForTest(UAcUiInventoryModel& Model, FAcUiInventoryDetail Detail)
	{
		Detail.PlayerEpoch = Model.GetPlayerEpoch();
		Model.SetItemDetail(Detail);
	}

	static bool IsUiAppraisalKnownInRetailState(const UAcUiAppraisals& Appraisal, uint32 ObjectId,
		const AcBridgeFrame* Frame)
	{
		return Appraisal.IsObjectKnownInRetailState(ObjectId, Frame);
	}

	/** #10610: drive UAcUiInventory in automation tests without a live bridge. */
	static UAcUiInventory* MakeUiInventory(UAcInventoryDomain* InventoryDomain, UAcUiInventoryModel* InventoryModel)
	{
		UAcUiInventory* ModInventory = NewObject<UAcUiInventory>(GetTransientPackage());
		ModInventory->Bind(InventoryDomain, InventoryModel);
		return ModInventory;
	}

	static void SetUiInventoryTestTransport(UAcUiInventory& ModInventory, bool bCanOpenWorldContainer,
		TFunction<EAcNativeOpenContainerCheck(uint32, FString&)> CheckOpenContainer = {},
		TFunction<bool(uint32)> CanOfferItemTo = {})
	{
		ModInventory.TestTransport = MakeUnique<UAcUiInventory::FTestTransport>();
		ModInventory.TestTransport->bCanOpenWorldContainer = bCanOpenWorldContainer;
		ModInventory.TestTransport->CheckOpenContainer = MoveTemp(CheckOpenContainer);
		ModInventory.TestTransport->CanOfferItemTo = MoveTemp(CanOfferItemTo);
	}

	static void StepUiInventory(UAcUiInventory& ModInventory, double Now, bool bInWorld = true,
		uint32 BridgeEpoch = 1u, int64 PlayerIid = 0x50000001ll, bool bHaveTeleport = false,
		bool bTeleportActive = false, uint32 TeleportSeq = 0u, uint32 NativeTeleportSeq = 0u)
	{
		ModInventory.Step(Now, bInWorld, BridgeEpoch, PlayerIid, bHaveTeleport, bTeleportActive,
			TeleportSeq, NativeTeleportSeq);
	}

	static void NotifyUiInventoryPlayerObjectUse(UAcUiInventory& ModInventory, uint32 ObjectId, double Now)
	{
		ModInventory.HandlePlayerObjectUseRequestedAt(ObjectId, Now);
	}

	/** #10577: a mod loader that has only these logic classes. */
	static UAcUiModDomain* MakeUiMods(TArray<TSubclassOf<UAcUiModLogic>> LogicClasses)
	{
		UAcUiModDomain* Mods = NewObject<UAcUiModDomain>(GetTransientPackage());
		Mods->LogicClasses = MoveTemp(LogicClasses);
		Mods->bLogicClassesResolved = true;
		return Mods;
	}
	static void RunUiModLogic(UAcUiModDomain& Mods, bool bInWorld)
	{
		Mods.RunLogic(bInWorld);
	}
	static void SetUiModLogicLifetime(UAcUiModLogic& Logic, EAcUiModLifetime Lifetime)
	{
		Logic.Lifetime = Lifetime;
	}

	/** #10577: mod settings under Root, with the test's clock. */
	static UAcUiModStorage* MakeUiModStorage(const FString& Root, TFunction<double()> Clock)
	{
		UAcUiModStorage* Storage = NewObject<UAcUiModStorage>(GetTransientPackage());
		Storage->Root = Root;
		Storage->ClockForTesting = MoveTemp(Clock);
		return Storage;
	}
	static void SetUiModStorageCharacter(UAcUiModStorage& Storage, uint32 PlayerId)
	{
		Storage.SetCharacter(PlayerId);
	}
	static void TickUiModStorage(UAcUiModStorage& Storage)
	{
		Storage.WriteChanged(false);
	}

	/** #10577: hotkeys of a mod named ModName, read from Input. */
	static UAcUiModHotkeys* MakeUiModHotkeys(const FString& ModName, UAcBridgeInput* Input)
	{
		UAcUiModHotkeys* Hotkeys = NewObject<UAcUiModHotkeys>(GetTransientPackage());
		Hotkeys->ModNameForTesting = ModName;
		Hotkeys->InputForTesting = Input;
		return Hotkeys;
	}
	static void DispatchUiModHotkeys(UAcUiModHotkeys& Hotkeys, bool bInWorld = true)
	{
		Hotkeys.Dispatch(Hotkeys.InputForTesting, bInWorld);
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS

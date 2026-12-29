#include "AcCharacterDomain.h"
#include "AcEntryWidgetBuilds.h"
#include "AcFrameContext.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcBridgeReader.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeLog.h"
#include "AcCharacterOperationPresentationPolicy.h"
#include "AcCharacterOperationController.h"
#include "AcCharacterSheet.h"
#include "AcCharacterSheetTypes.h"
#include "AcExperienceBarWidget.h"
#include "AcInventoryDomain.h"
#include "AcItemTooltipText.h"
#include "AcMagicDomain.h"
#include "AcMessageShadowDomain.h"
#include "AcNotificationsDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcTitleModel.h"
#include "AcRetailCharacterPages.h"
#include "AcRetailCharacterText.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcWorldTooltipDomain.h"

#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformFileManager.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	const TCHAR* CharacterCatalogSchema =
		TEXT("mattekar.character.definitions.v1");

	bool AcJsonUInt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, uint32& Out)
	{
		double Value = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Field, Value) ||
			Value < 0.0 || Value > static_cast<double>(MAX_uint32) ||
			Value != FMath::FloorToDouble(Value))
		{
			return false;
		}
		Out = static_cast<uint32>(Value);
		return true;
	}

	FString AcFallbackStatName(uint32 Kind, uint32 Id)
	{
		if (Kind == AC_CHARACTER_STAT_PRIMARY)
		{
			static const TCHAR* Names[] = {
				TEXT(""), TEXT("Strength"), TEXT("Endurance"), TEXT("Quickness"),
				TEXT("Coordination"), TEXT("Focus"), TEXT("Self"),
			};
			if (Id < UE_ARRAY_COUNT(Names))
			{
				return Names[Id];
			}
		}
		else
		{
			switch (Id)
			{
			case 1: return TEXT("Health");
			case 3: return TEXT("Stamina");
			case 5: return TEXT("Mana");
			default: break;
			}
		}
		return FString::Printf(TEXT("Stat %u"), Id);
	}
}

UAcTitleModel* UAcCharacterDomain::GetTitleModel() const
{
	return Subsystem ? Subsystem->GetTitleModel() : nullptr;
}

UAcHousingModel* UAcCharacterDomain::GetHousingModel() const
{
	return Subsystem ? Subsystem->GetHousingModel() : nullptr;
}

FAcCharacterSheetIdentity UAcCharacterDomain::GetSheetIdentity() const
{
	FAcCharacterSheetIdentity Identity;
	if (Subsystem == nullptr || Model == nullptr || !Model->IsValid())
	{
		return Identity;
	}
	// Both are registered after this domain, so they are found when asked rather than at Initialize.
	if (const UAcWorldTooltipDomain* Names = Subsystem->GetDomain<UAcWorldTooltipDomain>())
	{
		Identity.Name = Names->FindOwnName(Model->PlayerIid);
	}
	FString Origin;
	const UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>();
	if (const UAcUiInventoryModel* Traits = Inventory ? Inventory->GetModel() : nullptr)
	{
		if (Traits->IsHeritageKnown())
		{
			// Retail's own words ("Male Sho") from the player's DATs; the heritage alone without them.
			const int32 Gender = Traits->IsGenderKnown() ? Traits->GetGender() : 0;
			Origin = IAcOriginalViewUiAppearance::GetRetail()->FindRetailHeritageAndGender(
				static_cast<uint32>(Traits->GetHeritageGroup()), static_cast<uint32>(FMath::Max(Gender, 0)));
			if (Origin.IsEmpty())
			{
				Origin = AcItemTooltipText::HeritageName(Traits->GetHeritageGroup()).ToString();
				if (!Origin.IsEmpty() && Gender == 1)
				{
					Origin = TEXT("Male ") + Origin;
				}
				else if (!Origin.IsEmpty() && Gender == 2)
				{
					Origin = TEXT("Female ") + Origin;
				}
			}
		}
		switch (Traits->GetPlayerKillerStatus())
		{
		case EAcPlayerKillerStatus::NonPlayerKiller:
			Identity.PlayerKillerStatus = NSLOCTEXT("MattekarCharacter", "NonPlayerKiller", "Non-Player Killer");
			break;
		case EAcPlayerKillerStatus::PlayerKiller:
			Identity.PlayerKillerStatus = NSLOCTEXT("MattekarCharacter", "PlayerKiller", "Player Killer");
			break;
		case EAcPlayerKillerStatus::PlayerKillerLite:
			Identity.PlayerKillerStatus = NSLOCTEXT("MattekarCharacter", "PlayerKillerLite", "Player Killer Lite");
			break;
		default:
			break;
		}
	}
	FString Title;
	if (const UAcTitleModel* Titles = GetTitleModel())
	{
		Title = Titles->GetCurrentTitleName();
	}
	if (!Origin.IsEmpty() && !Title.IsEmpty())
	{
		Identity.Description = FText::Format(NSLOCTEXT("MattekarCharacter", "IdentityOriginTitle", "{0} {1}"),
			FText::FromString(Origin), FText::FromString(Title));
	}
	else
	{
		Identity.Description = FText::FromString(Origin.IsEmpty() ? Title : Origin);
	}
	return Identity;
}

bool UAcCharacterDomain::GetCharacterInformation(FAcCharacterInformation& OutInformation) const
{
	if (Subsystem == nullptr || Model == nullptr || !Model->IsValid())
	{
		return false;
	}
	const uint32 PlayerId = PresentedPlayerIid != 0u ? PresentedPlayerIid : Model->PlayerIid;
	const UAcMessageShadowDomain* Shadow = Subsystem->GetDomain<UAcMessageShadowDomain>();
	const AcCore::FPlayerDescriptionQualities* Qualities = Shadow ? Shadow->FindPlayerQualities(PlayerId) : nullptr;
	if (!Qualities)
	{
		return false;
	}
	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	OutInformation = AcRetailCharacter::ReadInformation(*Qualities,
		Inventory ? Inventory->GetCurrentBurden() : 0, Inventory ? Inventory->GetMaximumBurden() : 0);
	return true;
}

bool UAcCharacterDomain::ActivateSetTitleForDiagnostic(int32 TitleId)
{
	return CharacterSheetWidget != nullptr &&
		CharacterSheetWidget->ActivateSetTitleForDiagnostic(TitleId);
}

void UAcCharacterDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Registered before this domain (AcBridgeSubsystem.cpp's roster).
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	Model = NewObject<UAcCharacterModel>(this);
	Model->OwnerDomain = this;
	bCatalogValid = LoadCatalog();
	Model->SetUnavailable(bCatalogValid, LevelThresholds);
	// The raise/train optimistic-op + reconcile state machine lives on its own controller; it reads the
	// Model, Subsystem, and character-sheet widget live through the friend back-pointer.
	OperationController = NewObject<UAcCharacterOperationController>(this);
	OperationController->Initialize(*this);
	RetailPages = NewObject<UAcRetailCharacterPages>(this);
	RetailPages->Initialize(*this);
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcCharacterDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	const TWeakObjectPtr<UAcCharacterDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.TabCount = static_cast<int32>(EAcCharacterSheetTab::Luminance) + 1;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		UAcCharacterDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		if (Tab != INDEX_NONE)
		{
			// A tab click's path: selection and search are left as the player left them.
			Outcome.Via = TEXT("UAcCharacterDomain::ShowCharacterSheetTab");
			return Domain->ShowCharacterSheetTab(Tab);
		}
		Domain->SetCharacterSheetVisible(true);
		Outcome.Via = TEXT("UAcCharacterDomain::SetCharacterSheetVisible(true)");
		return true;
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcCharacterDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		Domain->SetCharacterSheetVisible(false);
		Outcome.Via = TEXT("UAcCharacterDomain::SetCharacterSheetVisible(false)");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcCharacterDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		Domain->ToggleCharacterSheet();
		Outcome.Via = TEXT("UAcCharacterDomain::ToggleCharacterSheet");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("CharacterSheet"), MoveTemp(Hooks));
}

void UAcCharacterDomain::Deinitialize()
{
	if (OperationController) { OperationController->CancelTrainProposal(FString(), false); }
	if (RetailPages)
	{
		RetailPages->Reset();
		RetailPages = nullptr;
	}
	TeardownCharacterSheet();
	TeardownExperienceBar();
	if (Model)
	{
		Model->OwnerDomain.Reset();
		Model->SetUnavailable(bCatalogValid, LevelThresholds);
	}
	Model = nullptr;
	Subsystem = nullptr;
	Notifications = nullptr;
	PrimaryDefinitions.Reset();
	VitalDefinitions.Reset();
	SkillDefinitions.Reset();
	AugmentationDefinitions.Reset();
	AugmentationOrder.Reset();
	LevelThresholds.Reset();
	LastCharacterSeq = 0;
	LastBuffSplitSeq = 0;
	LatestBuffSplit = FAcCharacterBuffSplitState();
	if (OperationController) { OperationController->Reset(); }
	PresentedWriterPid = 0;
	PresentedPlayerEpoch = 0;
	PresentedPlayerIid = 0;
	PresentedCharacterGeneration = 0;
	bPresentedFromCore = false;
	SnapshotApplyCount = 0;
	ResolvedCharacterSheetClass = nullptr;
	bCharacterSheetClassResolved = false;
}

void UAcCharacterDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Ctx;
	(void)Dt;
	if (Ctx.bInWorld)
	{
		if (AcEntryWidgetBuilds::MayBuild(CharacterSheetWidget == nullptr))
		{
			EnsureCharacterSheet();
		}
		EnsureExperienceBar();
		HandleToggleKey();
	}
	else
	{
		TeardownExperienceBar();
	}
	// Last in the tick, after this tick's results and snapshot, and by this tick's world: a line they replace is
	// never said, and one answered on the first frame out of world waits for the world (#2559).
	ON_SCOPE_EXIT
	{
		// #8324: the session's gains, after this tick's snapshot (in either view: Original View keeps the session).
		const double Now = FPlatformTime::Seconds();
		if (Ctx.bInWorld && Model && Model->IsValid())
		{
			ProgressTracker.Observe(Now, Model->PlayerIid, Model->GetTotalXp(), Model->GetAvailableLuminance());
		}
		else
		{
			ProgressTracker.Pause(Now);
		}
		OperationController->TickNotices(Ctx.bInWorld);
		if (RetailPages)
		{
			RetailPages->Tick(Ctx.bInWorld);
		}
	};
	// Expire an open train confirmation (runs unconditionally, before the bridge null-guard).
	OperationController->TickExpireProposal();
	OperationController->TickExpireQuarantine();
	if (Subsystem == nullptr || Model == nullptr ||
		Subsystem->GetReader() == nullptr)
	{
		return;
	}
	// Consume + acknowledge the next authoritative operation result.
	OperationController->ProcessPendingResults();
	FAcCharacterSnapshotState Snapshot;
	if (Subsystem->GetReader()->ReadCharacter(LastCharacterSeq, Snapshot))
	{
		if (Snapshot.bValid && Snapshot.bComplete)
		{
			uint32 CurrentWriterPid = 0u;
			Subsystem->GetReader()->GetWriterPid(CurrentWriterPid);
			const FAcCharacterPresentationIdentity Presented
			{
				PresentedCharacterGeneration != 0u,
				PresentedWriterPid,
				Model->BridgeEpoch,
				PresentedPlayerEpoch,
				PresentedPlayerIid,
				PresentedCharacterGeneration
			};
			const FAcCharacterPresentationIdentity Current
			{
				true,
				CurrentWriterPid,
				Snapshot.BridgeEpoch,
				Snapshot.PlayerEpoch,
				Snapshot.PlayerIid,
				Snapshot.Generation
			};
			if (Snapshot.bFromCore || bPresentedFromCore ||
				AcCharacterPresentationNeedsRefresh(
					Presented, Current))
			{
				ApplySnapshot(Snapshot);
			}
		}
		else
		{
			PresentedCharacterGeneration = 0u;
			bPresentedFromCore = false;
			Model->SetUnavailable(bCatalogValid, LevelThresholds);
		}
	}
	// v107 (#1926): the helpful/harmful split rides its own seqlock right after the snapshot; it is
	// attached only to the snapshot with its player and generation (a split read a tick before or
	// after its snapshot attaches when the other arrives).
	Subsystem->GetReader()->ReadCharacterBuffSplit(LastBuffSplitSeq, LatestBuffSplit);
	Model->ApplyBuffSplit(LatestBuffSplit);
	OperationController->ReconcileLocalOperation();
}

void UAcCharacterDomain::OnBridgeLost()
{
	// Operation teardown (cancel the proposal, reset result/diagnostic bookkeeping, quarantine the
	// in-flight op) lives on the controller; the snapshot cursor + presentation state are the domain's.
	OperationController->OnBridgeLost();
	if (RetailPages)
	{
		RetailPages->Reset();
	}
	if (CharacterSheetWidget)
	{
		// The key that closes it works only in the world, so an open sheet would stay over the lobby (#10258).
		CharacterSheetWidget->SetCharacterSheetOpen(false);
	}
	LastCharacterSeq = 0;
	LastBuffSplitSeq = 0;
	LatestBuffSplit = FAcCharacterBuffSplitState();
	PresentedCharacterGeneration = 0u;
	bPresentedFromCore = false;
	if (Model)
	{
		Model->SetUnavailable(bCatalogValid, LevelThresholds);
	}
}

FAcCharacterCatalogEntry UAcCharacterDomain::StatDefinition(
	uint32 Kind, uint32 Id) const
{
	const TMap<uint32, FAcCharacterCatalogEntry>& Definitions =
		Kind == AC_CHARACTER_STAT_PRIMARY
			? PrimaryDefinitions : VitalDefinitions;
	if (const FAcCharacterCatalogEntry* Found = Definitions.Find(Id))
	{
		return *Found;
	}
	FAcCharacterCatalogEntry Fallback;
	Fallback.Name = AcFallbackStatName(Kind, Id);
	return Fallback;
}

void UAcCharacterDomain::ApplySnapshot(
	const FAcCharacterSnapshotState& Snapshot)
{
	uint32 CurrentWriterPid = 0;
	if (Subsystem != nullptr && Subsystem->GetReader() != nullptr)
	{
		Subsystem->GetReader()->GetWriterPid(CurrentWriterPid);
	}
	const bool bDifferentProcess = AcCharacterOperationWriterChanged(
		PresentedWriterPid, CurrentWriterPid);
	const bool bDifferentPlayer = PresentedPlayerEpoch != 0u &&
		(Snapshot.PlayerEpoch != PresentedPlayerEpoch ||
		 Snapshot.PlayerIid != PresentedPlayerIid);
	const bool bDifferentIdentity = bDifferentProcess || bDifferentPlayer;
	if (bDifferentIdentity && CharacterSheetWidget != nullptr)
	{
		CharacterSheetWidget->SetCharacterSheetOpen(false);
	}
	if (CurrentWriterPid != 0u)
	{
		PresentedWriterPid = CurrentWriterPid;
	}
	PresentedPlayerEpoch = Snapshot.PlayerEpoch;
	PresentedPlayerIid = Snapshot.PlayerIid;
	PresentedCharacterGeneration = Snapshot.Generation;
	bPresentedFromCore = Snapshot.bFromCore;
	++SnapshotApplyCount;

	auto ToInt64 = [](uint64 Value)
	{
		return Value <= static_cast<uint64>(MAX_int64)
			? static_cast<int64>(Value) : MAX_int64;
	};
	TArray<FAcCharacterStatValue> Primaries;
	Primaries.Reserve(Snapshot.Primaries.Num());
	for (const FAcCharacterStatState& Source : Snapshot.Primaries)
	{
		const FAcCharacterCatalogEntry Definition =
			StatDefinition(Source.Kind, Source.Id);
		FAcCharacterStatValue& Value = Primaries.AddDefaulted_GetRef();
		Value.Id = static_cast<int32>(Source.Id);
		Value.Kind = EAcCharacterStatKind::Primary;
		Value.Name = Definition.Name;
		Value.Description = Definition.Description;
		Value.Flags = Source.Flags;
		Value.BaseValue = static_cast<int32>(Source.BaseValue);
		Value.EffectiveValue = static_cast<int32>(Source.EffectiveValue);
		Value.CurrentValue = static_cast<int32>(Source.CurrentValue);
		Value.InvestedXp = ToInt64(Source.InvestedXp);
		Value.CostToRaise1 = ToInt64(Source.CostToRaise1);
		Value.CostToRaise10 = ToInt64(Source.CostToRaise10);
		Value.InnateValue = static_cast<int32>(FMath::Min<uint32>(Source.InnateValue, MAX_int32));
		Value.bInnateKnown = Source.bInnateKnown;
	}

	TArray<FAcCharacterStatValue> Vitals;
	Vitals.Reserve(Snapshot.Vitals.Num());
	for (const FAcCharacterStatState& Source : Snapshot.Vitals)
	{
		const FAcCharacterCatalogEntry Definition =
			StatDefinition(Source.Kind, Source.Id);
		FAcCharacterStatValue& Value = Vitals.AddDefaulted_GetRef();
		Value.Id = static_cast<int32>(Source.Id);
		Value.Kind = EAcCharacterStatKind::Vital;
		Value.Name = Definition.Name;
		Value.Description = Definition.Description;
		Value.Flags = Source.Flags;
		Value.BaseValue = static_cast<int32>(Source.BaseValue);
		Value.EffectiveValue = static_cast<int32>(Source.EffectiveValue);
		Value.CurrentValue = static_cast<int32>(Source.CurrentValue);
		Value.InvestedXp = ToInt64(Source.InvestedXp);
		Value.CostToRaise1 = ToInt64(Source.CostToRaise1);
		Value.CostToRaise10 = ToInt64(Source.CostToRaise10);
	}

	TArray<FAcCharacterSkillValue> Skills;
	Skills.Reserve(Snapshot.Skills.Num());
	for (const FAcCharacterSkillState& Source : Snapshot.Skills)
	{
		FAcCharacterCatalogEntry Definition;
		if (const FAcCharacterCatalogEntry* Found =
			SkillDefinitions.Find(Source.Id))
		{
			Definition = *Found;
		}
		else
		{
			Definition.Name =
				FString::Printf(TEXT("Skill %u"), Source.Id);
		}
		// #9039: the session's own skill table names and describes its skills, as retail reads them.
		if (Source.bInSkillTable)
		{
			Definition.Name = Source.Name;
			Definition.Description = Source.Description;
			Definition.Category = Source.Category;
			Definition.Attribute1 = Source.Attribute1;
			Definition.Attribute2 = Source.Attribute2;
			Definition.FormulaDivisor = Source.FormulaDivisor;
		}
		FAcCharacterSkillValue& Value = Skills.AddDefaulted_GetRef();
		Value.Id = static_cast<int32>(Source.Id);
		Value.Name = Definition.Name;
		Value.Description = Definition.Description;
		Value.Category = static_cast<int32>(Definition.Category);
		Value.GoverningAttribute1 =
			static_cast<int32>(Definition.Attribute1);
		Value.GoverningAttribute2 =
			static_cast<int32>(Definition.Attribute2);
		Value.FormulaDivisor =
			static_cast<int32>(Definition.FormulaDivisor);
		Value.Flags = Source.Flags;
		Value.AdvancementClass =
			static_cast<EAcCharacterAdvancementClass>(
				Source.AdvancementClass);
		Value.DisplayOrder = static_cast<int32>(Source.DisplayOrder);
		Value.BaseValue = static_cast<int32>(Source.BaseValue);
		Value.EffectiveValue = static_cast<int32>(Source.EffectiveValue);
		Value.TrainCreditCost =
			static_cast<int32>(Source.TrainCreditCost);
		Value.InvestedXp = ToInt64(Source.InvestedXp);
		Value.CostToRaise1 = ToInt64(Source.CostToRaise1);
		Value.CostToRaise10 = ToInt64(Source.CostToRaise10);
		Value.Level = static_cast<int32>(Source.Level);
		Value.bLevelKnown = Source.bLevelKnown;
		Value.bNeedsTraining = Source.bNeedsTraining;
	}

	TMap<uint32, uint32> RankByCatalogId;
	for (const FAcCharacterAugmentationState& Source :
		Snapshot.Augmentations)
	{
		RankByCatalogId.Add(Source.CatalogId, Source.Rank);
	}
	TArray<FAcCharacterAugmentationValue> Augmentations;
	if (bCatalogValid)
	{
		Augmentations.Reserve(AugmentationOrder.Num());
		for (uint32 CatalogId : AugmentationOrder)
		{
			const FAcCharacterCatalogEntry* Definition =
				AugmentationDefinitions.Find(CatalogId);
			if (Definition == nullptr)
			{
				continue;
			}
			FAcCharacterAugmentationValue& Value =
				Augmentations.AddDefaulted_GetRef();
			Value.CatalogId = static_cast<int32>(CatalogId);
			Value.Name = Definition->Name;
			Value.Description = Definition->Description;
			Value.Category = Definition->CategoryName;
			Value.Rank = static_cast<int32>(
				RankByCatalogId.FindRef(CatalogId));
			Value.MaximumRank =
				static_cast<int32>(Definition->MaximumRank);
			Value.bAcquired = Value.Rank > 0;
		}
	}
	else
	{
		Augmentations.Reserve(Snapshot.Augmentations.Num());
		for (const FAcCharacterAugmentationState& Source :
			Snapshot.Augmentations)
		{
			FAcCharacterAugmentationValue& Value =
				Augmentations.AddDefaulted_GetRef();
			Value.CatalogId = static_cast<int32>(Source.CatalogId);
			Value.Name = FString::Printf(
				TEXT("Augmentation %u"), Source.CatalogId);
			Value.Rank = static_cast<int32>(Source.Rank);
			Value.bAcquired = true;
		}
	}

	Model->SetLuminance(Snapshot.AvailableLuminance, Snapshot.MaximumLuminance, Snapshot.LuminanceAuras);
	Model->ReplaceSnapshot(
		bCatalogValid,
		Snapshot.BridgeEpoch,
		Snapshot.PlayerEpoch,
		Snapshot.PlayerIid,
		Snapshot.Generation,
		Snapshot.TotalXp,
		Snapshot.AvailableXp,
		Snapshot.Level,
		Snapshot.AvailableSkillCredits,
		MoveTemp(Primaries),
		MoveTemp(Vitals),
		MoveTemp(Skills),
		MoveTemp(Augmentations),
		// #8324: the session's own DAT table where the projection read one (a server's DATs set its highest level), else
		// the installed export's (retail's).
		Snapshot.LevelThresholds.Num() > 1 ? Snapshot.LevelThresholds : LevelThresholds,
		Snapshot.Vitae);
	// Validate an open quote against the replacement model, not the preceding snapshot.
	OperationController->OnSnapshotApplied(bDifferentIdentity);
	OperationController->ReconcileLocalOperation();
}

bool UAcCharacterDomain::CanRequestRaise(
	EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10,
	FString& OutReason) const
{
	if (OperationController)
	{
		return OperationController->CanRequestRaise(Target, TargetId, bRaise10, OutReason);
	}
	OutReason = TEXT("Character state is unavailable.");
	return false;
}

bool UAcCharacterDomain::RequestRaise(
	EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10)
{
	return OperationController
		? OperationController->RequestRaise(Target, TargetId, bRaise10) : false;
}

bool UAcCharacterDomain::CanRequestTrain(
	int32 SkillId, FString& OutReason) const
{
	if (OperationController)
	{
		return OperationController->CanRequestTrain(SkillId, OutReason);
	}
	OutReason = TEXT("Character state is unavailable.");
	return false;
}

bool UAcCharacterDomain::RequestTrain(int32 SkillId)
{
	return OperationController ? OperationController->RequestTrain(SkillId) : false;
}

bool UAcCharacterDomain::ConfirmTrainProposal()
{
	return OperationController ? OperationController->ConfirmTrainProposal() : false;
}

void UAcCharacterDomain::CancelTrainProposal(
	const FString& Message, bool bSetOperationState)
{
	if (OperationController) { OperationController->CancelTrainProposal(Message, bSetOperationState); }
}

bool UAcCharacterDomain::ActivateTrainConfirmationForDiagnostic(
	bool bConfirm)
{
	return OperationController
		? OperationController->ActivateTrainConfirmationForDiagnostic(bConfirm) : false;
}

bool UAcCharacterDomain::IsTrainConfirmationPending() const
{
	return OperationController && OperationController->IsTrainConfirmationPending();
}

uint32 UAcCharacterDomain::GetTrainProposalSkillId() const
{
	return OperationController ? OperationController->GetTrainProposalSkillId() : 0u;
}

bool UAcCharacterDomain::HasDiagnosticOperationResult() const
{
	return OperationController && OperationController->HasDiagnosticOperationResult();
}

uint32 UAcCharacterDomain::GetDiagnosticOperation() const
{
	return OperationController ? OperationController->GetDiagnosticOperation() : 0u;
}

uint32 UAcCharacterDomain::GetDiagnosticTerminalState() const
{
	return OperationController ? OperationController->GetDiagnosticTerminalState() : 0u;
}

uint32 UAcCharacterDomain::GetDiagnosticAfterValue() const
{
	return OperationController ? OperationController->GetDiagnosticAfterValue() : 0u;
}

bool UAcCharacterDomain::IsCharacterSheetVisible() const
{
	if (RetailPages && RetailPages->IsHosting())
	{
		return RetailPages->IsOpen();
	}
	return CharacterSheetWidget != nullptr &&
		CharacterSheetWidget->IsCharacterSheetOpen();
}

bool UAcCharacterDomain::IsCantripsPageShown() const
{
	return CharacterSheetWidget != nullptr &&
		CharacterSheetWidget->IsEffectivelyShown() &&
		CharacterSheetWidget->GetActiveTab() == EAcCharacterSheetTab::Cantrips;
}

UTexture2D* UAcCharacterDomain::ResolveSpellIcon(uint32 IconId) const
{
	if (IconId == 0u || Subsystem == nullptr)
	{
		return nullptr;
	}
	const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	return Magic != nullptr ? Magic->ResolveSpellIcon(IconId) : nullptr;
}

uint64 UAcCharacterDomain::GetSpellIconResidencyGeneration() const
{
	if (Subsystem == nullptr)
	{
		return 0u;
	}
	const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	return Magic != nullptr ? Magic->GetSpellIconResidencyGeneration() : 0u;
}

void UAcCharacterDomain::SetCharacterSheetVisible(bool bVisible)
{
	if (RetailPages && RetailPages->IsHosting())
	{
		if (bVisible && !RetailPages->IsOpen())
		{
			RetailPages->Open(static_cast<EAcCharacterSheetTab>(RetailPages->GetTab()));
		}
		else if (!bVisible)
		{
			RetailPages->Close();
			// An explicit close applies to this domain even if Information restored its Skills page.
			if (RetailPages->IsOpen())
			{
				RetailPages->Close();
			}
		}
		return;
	}
	if (!bVisible && OperationController && OperationController->IsTrainConfirmationPending())
	{
		// Closing the sheet is the player's no: silent.
		OperationController->CancelTrainProposal(FString(), false);
	}
	if (bVisible)
	{
		// The entry tick builds the sheet in its turn (AcEntryWidgetBuilds); an open before then builds it now.
		EnsureCharacterSheet();
	}
	if (CharacterSheetWidget != nullptr)
	{
		CharacterSheetWidget->SetCharacterSheetOpen(bVisible);
	}
}

void UAcCharacterDomain::ToggleCharacterSheet()
{
	if (RetailPages && RetailPages->IsHosting())
	{
		RetailPages->ToggleStats();
		return;
	}
	SetCharacterSheetVisible(!IsCharacterSheetVisible());
}

bool UAcCharacterDomain::ShowCharacterSheetTab(int32 Tab)
{
	if (RetailPages && RetailPages->IsHosting())
	{
		return Tab >= 0 && Tab <= static_cast<int32>(EAcCharacterSheetTab::Luminance) &&
			RetailPages->Open(static_cast<EAcCharacterSheetTab>(Tab));
	}
	if (Tab < 0 || Tab > static_cast<int32>(EAcCharacterSheetTab::Luminance))
	{
		return false;
	}
	SetCharacterSheetVisible(true);
	if (CharacterSheetWidget == nullptr)
	{
		return false;
	}
	CharacterSheetWidget->SelectTab(static_cast<EAcCharacterSheetTab>(Tab));
	return true;
}

int32 UAcCharacterDomain::GetCharacterSheetTab() const
{
	if (RetailPages && RetailPages->IsHosting())
	{
		return RetailPages->GetTab();
	}
	return CharacterSheetWidget != nullptr
		? static_cast<int32>(CharacterSheetWidget->GetActiveTab()) : -1;
}

int32 UAcCharacterDomain::GetCharacterSheetVisibleRows() const
{
	return CharacterSheetWidget != nullptr
		? CharacterSheetWidget->GetVisibleRowCount() : 0;
}

int32 UAcCharacterDomain::GetCharacterSheetSelectedRow() const
{
	return CharacterSheetWidget != nullptr
		? CharacterSheetWidget->GetSelectedRowId() : 0;
}

FString UAcCharacterDomain::GetCharacterSheetSearchText() const
{
	return CharacterSheetWidget != nullptr
		? CharacterSheetWidget->GetSkillSearchText() : FString();
}

FString UAcCharacterDomain::GetResolvedCharacterSheetClassPath() const
{
	return ResolvedCharacterSheetClass
		? ResolvedCharacterSheetClass->GetPathName() : FString();
}

uint64 UAcCharacterDomain::GetCharacterSheetContentRebuildCount() const
{
	return CharacterSheetWidget != nullptr
		? CharacterSheetWidget->GetContentRebuildCount() : 0u;
}

FVector2D UAcCharacterDomain::GetCharacterSheetFrameSize() const
{
	return CharacterSheetWidget != nullptr
		? CharacterSheetWidget->GetFrameSize()
		: FVector2D::ZeroVector;
}

bool UAcCharacterDomain::ConfigureCharacterSheetDiagnostic(
	bool bVisible, int32 Tab, const FString& SearchText)
{
	if (CharacterSheetWidget == nullptr || Tab < 0 ||
		Tab > static_cast<int32>(EAcCharacterSheetTab::Luminance))
	{
		return false;
	}
	CharacterSheetWidget->SelectTab(
		static_cast<EAcCharacterSheetTab>(Tab));
	CharacterSheetWidget->SetSkillSearchText(SearchText);
	CharacterSheetWidget->SetCharacterSheetOpen(bVisible);
	if (bVisible && Tab != static_cast<int32>(EAcCharacterSheetTab::Summary))
	{
		CharacterSheetWidget->SelectFirstVisibleRow();
	}
	return true;
}

void UAcCharacterDomain::EnsureCharacterSheet()
{
	if (CharacterSheetWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr ||
		GEngine->GameViewport == nullptr)
	{
		return;
	}
	CharacterSheetWidget = CreateWidget<UAcCharacterSheetWidget>(
		World, ResolveCharacterSheetClass());
	if (CharacterSheetWidget != nullptr)
	{
		CharacterSheetWidget->SetCharacterDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, CharacterSheetWidget);
		CharacterSheetWidget->SetCharacterSheetOpen(false);
	}
}

void UAcCharacterDomain::TeardownCharacterSheet()
{
	CancelTrainProposal(FString(), false);
	if (CharacterSheetWidget != nullptr)
	{
		CharacterSheetWidget->RemoveFromParent();
		CharacterSheetWidget->SetCharacterDomain(nullptr);
		CharacterSheetWidget = nullptr;
	}
}

void UAcCharacterDomain::EnsureExperienceBar()
{
	if (ExperienceBar != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	ExperienceBar = CreateWidget<UAcExperienceBarWidget>(World, UAcExperienceBarWidget::StaticClass());
	if (ExperienceBar != nullptr)
	{
		UAcUiWindowManager::PresentIn(Subsystem, ExperienceBar);
		ExperienceBar->SetCharacterDomain(this);
		ExperienceBar->SetCharacterModel(Model);
	}
}

FAcProgressRates UAcCharacterDomain::GetProgressRates() const
{
	return ProgressTracker.GetRates(FPlatformTime::Seconds());
}

void UAcCharacterDomain::ResetProgressTracking()
{
	ProgressTracker.Reset(FPlatformTime::Seconds());
}

bool UAcCharacterDomain::ReportProgress(bool bFellowship)
{
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!UiModel || !Model || !Model->IsValid() || !ProgressTracker.HasSession())
	{
		return false;
	}
	const FAcExperienceProgress Xp = AcExperienceProgress::Compute(Model->GetLevel(), Model->GetTotalXp(),
		Model->GetAvailableXp(), Model->GetLevelThresholds());
	const FAcLuminanceProgress Luminance = AcExperienceProgress::ComputeLuminance(Model->GetAvailableLuminance(),
		Model->GetMaximumLuminance());
	const FString Report = AcExperienceProgress::BuildReport(Xp, Luminance, GetProgressRates());
	return !Report.IsEmpty() && UiModel->SendChat((bFellowship ? TEXT("/f ") : TEXT("/a ")) + Report);
}

void UAcCharacterDomain::TeardownExperienceBar()
{
	if (ExperienceBar != nullptr)
	{
		ExperienceBar->RemoveFromParent();
		ExperienceBar->SetCharacterModel(nullptr);
		ExperienceBar->SetCharacterDomain(nullptr);
		ExperienceBar = nullptr;
	}
}

void UAcCharacterDomain::HandleToggleKey()
{
	// A missing sheet is built by the open it asks for (the entry tick may not have reached it yet).
	if (Subsystem == nullptr)
	{
		return;
	}
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<SWidget> Focused =
			FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Focused.IsValid() &&
			Focused->GetTypeAsString().Contains(TEXT("EditableText")))
		{
			return;
		}
	}
	UAcBridgeInput* Input = Subsystem->GetInputSource();
	if (Input == nullptr)
	{
		return;
	}
	if (Input->ConsumeActionPressed(TEXT("ui.character_sheet")))
	{
		if (RetailPages && RetailPages->IsHosting())
		{
			if (RetailPages->IsOpen() && RetailPages->GetTab() == static_cast<int32>(EAcCharacterSheetTab::Summary))
			{
				RetailPages->Close();
			}
			else
			{
				RetailPages->Open(EAcCharacterSheetTab::Summary);
			}
		}
		else
		{
			ToggleCharacterSheet();
		}
	}
	// #3698: retail's F8 / F9 panel keys, the sheet's Attributes and Skills tabs.
	else if (Input->ConsumeActionPressed(TEXT("ui.attributes")))
	{
		ToggleCharacterSheetTab(static_cast<int32>(EAcCharacterSheetTab::Attributes));
	}
	else if (Input->ConsumeActionPressed(TEXT("ui.skills")))
	{
		ToggleCharacterSheetTab(static_cast<int32>(EAcCharacterSheetTab::Skills));
	}
}

void UAcCharacterDomain::ToggleCharacterSheetTab(int32 Tab)
{
	if (RetailPages && RetailPages->IsHosting())
	{
		if (RetailPages->IsOpen() && RetailPages->GetTab() == Tab)
		{
			// Closing Information may restore Skills Management. The toggle closes only the page it named.
			RetailPages->Close();
		}
		else
		{
			ShowCharacterSheetTab(Tab);
		}
		return;
	}
	if (IsCharacterSheetVisible() && GetCharacterSheetTab() == Tab)
	{
		SetCharacterSheetVisible(false);
		return;
	}
	ShowCharacterSheetTab(Tab);
}

TSubclassOf<UAcCharacterSheetWidget>
UAcCharacterDomain::ResolveCharacterSheetClass()
{
	if (bCharacterSheetClassResolved)
	{
		return ResolvedCharacterSheetClass;
	}
	bCharacterSheetClassResolved = true;
	ResolvedCharacterSheetClass = UAcCharacterSheetWidget::StaticClass();
	if (!CharacterSheetWidgetClass.IsNull())
	{
		if (UClass* Loaded = CharacterSheetWidgetClass.LoadSynchronous();
			Loaded != nullptr &&
			Loaded->IsChildOf(UAcCharacterSheetWidget::StaticClass()))
		{
			ResolvedCharacterSheetClass = Loaded;
		}
	}
	return ResolvedCharacterSheetClass;
}

bool UAcCharacterDomain::LoadCatalog()
{
	PrimaryDefinitions.Reset();
	VitalDefinitions.Reset();
	SkillDefinitions.Reset();
	AugmentationDefinitions.Reset();
	AugmentationOrder.Reset();
	LevelThresholds.Reset();
	TMap<uint32, FAcCharacterCatalogEntry> ParsedPrimaries;
	TMap<uint32, FAcCharacterCatalogEntry> ParsedVitals;
	TMap<uint32, FAcCharacterCatalogEntry> ParsedSkills;
	TMap<uint32, FAcCharacterCatalogEntry> ParsedAugmentations;
	TArray<uint32> ParsedAugmentationOrder;
	TArray<int64> ParsedLevelThresholds;

	const FString Path = FPaths::Combine(
		FPaths::ProjectContentDir(), TEXT("Mattekar"), TEXT("Character"),
		TEXT("character_definitions_v1.json"));
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *Path))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("character definitions missing at %s; using id labels"),
			*Path);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader =
		TJsonReaderFactory<>::Create(Json);
	FString Schema;
	double Version = 0.0;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) ||
		!Root->TryGetNumberField(TEXT("version"), Version) ||
		Schema != CharacterCatalogSchema || Version != 1.0)
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("character definitions schema is missing or unsupported"));
		return false;
	}

	auto ReadStatArray = [](
		const TArray<TSharedPtr<FJsonValue>>* Values,
		TMap<uint32, FAcCharacterCatalogEntry>& Out) -> bool
	{
		if (Values == nullptr)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& JsonValue : *Values)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			uint32 Id = 0;
			if (!JsonValue.IsValid() ||
				!JsonValue->TryGetObject(Object) ||
				Object == nullptr || !Object->IsValid() ||
				!AcJsonUInt(*Object, TEXT("id"), Id) ||
				Id == 0u || Out.Contains(Id))
			{
				return false;
			}
			FAcCharacterCatalogEntry Entry;
			if (!(*Object)->TryGetStringField(TEXT("name"), Entry.Name) ||
				Entry.Name.IsEmpty())
			{
				return false;
			}
			(*Object)->TryGetStringField(
				TEXT("description"), Entry.Description);
			Out.Add(Id, MoveTemp(Entry));
		}
		return true;
	};

	const TArray<TSharedPtr<FJsonValue>>* Primaries = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Vitals = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Skills = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Augmentations = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Thresholds = nullptr;
	if (!Root->TryGetArrayField(TEXT("primaries"), Primaries) ||
		!Root->TryGetArrayField(TEXT("vitals"), Vitals) ||
		!Root->TryGetArrayField(TEXT("skills"), Skills) ||
		!Root->TryGetArrayField(TEXT("augmentations"), Augmentations) ||
		!Root->TryGetArrayField(TEXT("level_thresholds"), Thresholds) ||
		!ReadStatArray(Primaries, ParsedPrimaries) ||
		!ReadStatArray(Vitals, ParsedVitals) ||
		ParsedPrimaries.Num() != 6 || ParsedVitals.Num() != 3)
	{
		return false;
	}

	for (const TSharedPtr<FJsonValue>& JsonValue : *Skills)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		uint32 Id = 0;
		if (!JsonValue.IsValid() || !JsonValue->TryGetObject(Object) ||
			Object == nullptr || !Object->IsValid() ||
			!AcJsonUInt(*Object, TEXT("id"), Id) ||
			Id == 0u || ParsedSkills.Contains(Id))
		{
			return false;
		}
		FAcCharacterCatalogEntry Entry;
		if (!(*Object)->TryGetStringField(TEXT("name"), Entry.Name) ||
			Entry.Name.IsEmpty() ||
			!AcJsonUInt(*Object, TEXT("category"), Entry.Category) ||
			!AcJsonUInt(*Object, TEXT("minimum_class"), Entry.MinimumLevel))
		{
			return false;
		}
		(*Object)->TryGetStringField(TEXT("description"), Entry.Description);
		const TSharedPtr<FJsonObject>* Formula = nullptr;
		if ((*Object)->TryGetObjectField(TEXT("formula"), Formula) &&
			Formula != nullptr && Formula->IsValid())
		{
			if (!AcJsonUInt(*Formula, TEXT("attribute1"), Entry.Attribute1) ||
				!AcJsonUInt(*Formula, TEXT("attribute2"), Entry.Attribute2) ||
				!AcJsonUInt(*Formula, TEXT("w"), Entry.FormulaW) ||
				!AcJsonUInt(*Formula, TEXT("x"), Entry.FormulaX) ||
				!AcJsonUInt(*Formula, TEXT("y"), Entry.FormulaY) ||
				!AcJsonUInt(*Formula, TEXT("z"), Entry.FormulaDivisor))
			{
				return false;
			}
		}
		ParsedSkills.Add(Id, MoveTemp(Entry));
	}
	if (ParsedSkills.Num() != 54)
	{
		return false;
	}

	for (const TSharedPtr<FJsonValue>& JsonValue : *Augmentations)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		uint32 Id = 0;
		if (!JsonValue.IsValid() || !JsonValue->TryGetObject(Object) ||
			Object == nullptr || !Object->IsValid() ||
			!AcJsonUInt(*Object, TEXT("id"), Id) || Id == 0u ||
			ParsedAugmentations.Contains(Id))
		{
			return false;
		}
		FAcCharacterCatalogEntry Entry;
		if (!(*Object)->TryGetStringField(TEXT("name"), Entry.Name) ||
			!(*Object)->TryGetStringField(
				TEXT("category"), Entry.CategoryName) ||
			!AcJsonUInt(
				*Object, TEXT("maximum_rank"), Entry.MaximumRank) ||
			Entry.Name.IsEmpty() || Entry.MaximumRank == 0u)
		{
			return false;
		}
		(*Object)->TryGetStringField(TEXT("description"), Entry.Description);
		ParsedAugmentations.Add(Id, MoveTemp(Entry));
		ParsedAugmentationOrder.Add(Id);
	}
	if (ParsedAugmentations.Num() != 41)
	{
		return false;
	}

	for (const TSharedPtr<FJsonValue>& JsonValue : *Thresholds)
	{
		FString Text;
		if (!JsonValue.IsValid() || !JsonValue->TryGetString(Text))
		{
			return false;
		}
		TCHAR* End = nullptr;
		const uint64 Value = FCString::Strtoui64(*Text, &End, 10);
		if (End == *Text || *End != 0 ||
			Value > static_cast<uint64>(MAX_int64))
		{
			return false;
		}
		ParsedLevelThresholds.Add(static_cast<int64>(Value));
	}
	if (ParsedLevelThresholds.Num() < 2)
	{
		return false;
	}
	for (int32 Index = 1; Index < ParsedLevelThresholds.Num(); ++Index)
	{
		if (ParsedLevelThresholds[Index] <
			ParsedLevelThresholds[Index - 1])
		{
			return false;
		}
	}
	PrimaryDefinitions = MoveTemp(ParsedPrimaries);
	VitalDefinitions = MoveTemp(ParsedVitals);
	SkillDefinitions = MoveTemp(ParsedSkills);
	AugmentationDefinitions = MoveTemp(ParsedAugmentations);
	AugmentationOrder = MoveTemp(ParsedAugmentationOrder);
	LevelThresholds = MoveTemp(ParsedLevelThresholds);
	UE_LOG(LogAcCharacter, Log,
		TEXT("loaded character definitions: %d skills, %d augmentations, %d levels"),
		SkillDefinitions.Num(), AugmentationDefinitions.Num(),
		LevelThresholds.Num());
	return true;
}

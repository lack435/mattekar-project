#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeInput.h"
#include "AcPlayerOptionCatalog.h"
#include "AcWorldStreamer.h"
#include "AcOverlayComposite.h"
#include "AcLegacyViewDomain.h"
#include "AcMarkerMirror.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcRadarDomain.h"
#include "AcActionBarDomain.h"
#include "AcVitalsHud.h"
#include "AcTargetHudDomain.h"
#include "AcTargetHud.h"
#include "AcChatDomain.h"
#include "AcUiModDomain.h"
#include "AcUiModel.h"
#include "AcUiInventoryModel.h"
#include "AcInventoryDomain.h"
#include "AcLocalSettingsScope.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcSettingsDomain.h"
#include "AcSettingsModel.h"
#include "MattekarSettingsSubsystem.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "HAL/PlatformTime.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AcBridgeToolset)

using AcBridgeToolsetPrivate::RaiseError;
using AcBridgeToolsetPrivate::GetActiveWorld;
using AcBridgeToolsetPrivate::GetMirrorSubsystem;

TArray<FAcMirroredActor> UAcBridgeToolset::DumpMirroredActors()
{
	TArray<FAcMirroredActor> Out;
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	if (Subsystem == nullptr)
	{
		RaiseError(TEXT("mirror subsystem not available (open the editor; the world must exist)."));
		return Out;
	}
	const UAcObjectMirror* Mirror = Subsystem->GetDomain<UAcObjectMirror>();
	if (Mirror == nullptr)
	{
		RaiseError(TEXT("object mirror domain not available."));
		return Out;
	}

	const UStaticMesh* Cube = Mirror->GetCubeMesh();
	const UAcCharacterPresentationDomain* CharacterPresentation =
		Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
	{
		AActor* Actor = Pair.Value.Get();
		if (Actor == nullptr)
		{
			continue;
		}

		FAcMirroredActor Info;
		Info.ObjectId = FString::Printf(TEXT("0x%08X"), Pair.Key);
		Info.ActorName = Actor->GetName();
		Info.Location = Actor->GetActorLocation();
		Info.Rotation = Actor->GetActorRotation();
		uint32 PlaybackAnimId = 0, PlaybackSeq = 0;
		if (CharacterPresentation != nullptr &&
			CharacterPresentation->GetAppliedPlayback(Pair.Key, PlaybackAnimId, PlaybackSeq))
		{
			Info.PlaybackAnimId = FString::Printf(TEXT("0x%08X"), PlaybackAnimId);
			Info.PlaybackSeq = static_cast<int64>(PlaybackSeq);
		}

		if (const AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(Actor))
		{
			if (const UStaticMeshComponent* Comp = MeshActor->GetStaticMeshComponent())
			{
				if (const UStaticMesh* Mesh = Comp->GetStaticMesh())
				{
					Info.Mesh = Mesh->GetName();
					Info.bRealMesh = (Mesh != Cube);
				}
			}
		}
		Out.Add(MoveTemp(Info));
	}
	return Out;
}

// v102 player traits (heritage + aetheria) as the synthetic assert checks them.
static void FillInventoryTraitStatus(FAcMirrorStatus& Status, const UAcUiInventoryModel& Inventory)
{
	Status.bInventoryHeritageKnown = Inventory.IsHeritageKnown();
	Status.InventoryHeritageGroup = Inventory.GetHeritageGroup();
	Status.bInventoryAetheriaKnown = Inventory.IsAetheriaKnown();
	Status.InventoryAetheriaBitfield = Inventory.GetAetheriaBitfield();
	// v199: 0 while unknown; the status is an EAcPlayerKillerStatus (1 NPK, 2 PK, 3 PK Lite).
	Status.InventoryGender = Inventory.GetGender();
	Status.InventoryPlayerKillerStatus = static_cast<int32>(Inventory.GetPlayerKillerStatus());
}

/** GetMirrorStatus: the settings shell, its draft model and the settings domain's gameplay
 *  apply diagnostics. */
static void AcMirrorStatusFillSettings(FAcMirrorStatus& Status, const UWorld& World)
{
	if (UGameInstance* GameInstance = World.GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Status.bSettingsMenuPresent = Settings->IsSystemMenuOpen();
			Status.bSettingsPageVisible = Settings->IsSettingsPageOpen();
			Status.bSettingsNativeFallback = Settings->IsUsingNativeFallback();
			Status.bSettingsShellWorldCurrent = Settings->IsShellBoundToCurrentWorld();
			Status.bSettingsAudioWorldCurrent = Settings->IsAudioRoutingBoundToCurrentWorld();
			Status.SettingsWidgetClass = Settings->GetResolvedWidgetClassPath();
			Status.bSettingsQuitRecoveryPending = Settings->IsQuitRecoveryPending();
			Status.bSettingsDisplayConfirmationPending =
				Settings->IsDisplayConfirmationPending();
			Status.SettingsDisplayConfirmationSeconds =
				Settings->GetDisplayConfirmationSecondsRemaining();
			Status.SettingsQuitStatus = Settings->GetQuitStatusText().ToString();
			Status.bLiveHideModeHost = Settings->IsLiveHideModeHost();
			Status.SettingsBindingScope = Settings->GetAccountBindingScope().Diagnostic;
			Status.bSettingsSafeZoneReady =
				Settings->HasSettingsCertificationLayout();
			Status.bSettingsLayoutContained =
				Settings->IsSettingsCertificationLayoutContainedInSafeZone();
			Status.bSettingsActionsVisible =
				Settings->AreSettingsCertificationActionsVisible();
			const FVector2D SettingsSize =
				Settings->GetSettingsCertificationLocalSize();
			Status.SettingsLocalWidth = SettingsSize.X;
			Status.SettingsLocalHeight = SettingsSize.Y;
			Status.SettingsFocusableControls =
				Settings->GetSettingsCertificationFocusableControlCount();
			Status.SettingsAccessibleControls =
				Settings->GetSettingsCertificationAccessibleControlCount();
			Status.SettingsFocusedControl =
				Settings->GetSettingsCertificationFocusedControl();
			Status.SettingsAnnouncementSerial = static_cast<int32>(
				Settings->GetSettingsAccessibilityAnnouncementSerial());
			Status.SettingsLastAnnouncement =
				Settings->GetLastSettingsAccessibilityAnnouncement().ToString();
			if (UAcSettingsModel* Model = Settings->GetSettingsModel())
			{
				Status.SettingsCategory = Model->GetSelectedCategory().ToString();
				Status.bSettingsDirty = Model->IsDirty();
				Status.bSettingsGameplayAvailable = Model->IsGameplayAvailable();
				Status.bSettingsGameplayPending = Model->IsGameplayApplyPending();
				Status.SettingsGameplayGeneration = static_cast<int64>(
					Model->GetGameplayGeneration());
				TArray<FString> GameplayValues;
				for (const FAcPlayerOptionDefinition& Definition :
					AcPlayerOptionCatalog::Entries())
				{
					bool bValue = false;
					if (Model->GetGameplayDraftValue(Definition.Id, bValue))
					{
						GameplayValues.Add(FString::Printf(TEXT("%s=%d"),
							*Definition.Id.ToString(), bValue ? 1 : 0));
					}
				}
				Status.SettingsGameplayValues = FString::Join(
					GameplayValues, TEXT(","));
				const FMattekarEngineSettingsValues& Engine = Model->GetDraftEngine();
				Status.SettingsResolutionX = Engine.Resolution.X;
				Status.SettingsResolutionY = Engine.Resolution.Y;
				Status.SettingsDisplayMode = Engine.DisplayMode;
				Status.bSettingsVSync = Engine.bVSync;
				Status.SettingsFrameRateLimit = Engine.FrameRateLimit;
				Status.SettingsResolutionScale = Engine.ResolutionScale;
				Status.SettingsOverallQuality = Model->GetDraftOverallPreset();
				Status.SettingsWeatherQuality = static_cast<int32>(
					Model->GetDraft().WeatherQuality);
				Status.SettingsViewDistanceQuality = Engine.ViewDistanceQuality;
				Status.SettingsAntiAliasingQuality = Engine.AntiAliasingQuality;
				Status.SettingsShadowQuality = Engine.ShadowQuality;
				Status.SettingsGlobalIlluminationQuality = Engine.GlobalIlluminationQuality;
				Status.SettingsReflectionQuality = Engine.ReflectionQuality;
				Status.SettingsPostProcessQuality = Engine.PostProcessQuality;
				Status.SettingsTextureQuality = Engine.TextureQuality;
				Status.SettingsEffectsQuality = Engine.EffectsQuality;
				Status.SettingsFoliageQuality = Engine.FoliageQuality;
				Status.SettingsShadingQuality = Engine.ShadingQuality;
				Status.SettingsLandscapeQuality = Engine.LandscapeQuality;
				Status.SettingsLookHorizontal = Model->GetDraft().LookHorizontalSensitivity;
				Status.SettingsLookVertical = Model->GetDraft().LookVerticalSensitivity;
				Status.bSettingsInvertVertical = Model->GetDraft().bInvertVerticalLook;
				for (const FAcInputBindingEntry& Entry : Model->GetDraftBindings().Entries)
				{
					Status.SettingsResolvedBindingSlots += Entry.Chord.IsValid() ? 1 : 0;
				}
			}
			if (UAcBridgeSubsystem* Bridge =
				World.GetSubsystem<UAcBridgeSubsystem>())
			{
				if (UAcSettingsDomain* Domain =
					Bridge->GetDomain<UAcSettingsDomain>())
				{
					Status.SettingsGameplayCompleted = static_cast<int32>(
						Domain->GetCompletedOptionCountForDiagnostics());
					Status.SettingsGameplayLastTerminalState = static_cast<int32>(
						Domain->GetLastTerminalStateForDiagnostics());
				}
			}
		}
	}
}

/** GetMirrorStatus: the pre-world model (roster, mode) and screen. */
static void AcMirrorStatusFillPreWorld(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcPreWorldModel* PreWorld =
			Subsystem.GetPreWorldModel())
	{
		Status.bPreWorldModelPresent = true;
		Status.bPreWorldConnected = PreWorld->IsConnected();
		Status.bPreWorldValid = PreWorld->IsValid();
		Status.bPreWorldStale = PreWorld->IsStale();
		Status.PreWorldGeneration = PreWorld->GetGeneration();
		Status.PreWorldSelectedGid = FString::Printf(
			TEXT("0x%08X"),
			static_cast<uint32>(PreWorld->GetSelectedGid()));
		Status.PreWorldAllowedCharacters =
			PreWorld->GetAllowedCharacters();
		Status.bPreWorldCanCreate = PreWorld->CanCreate();
		Status.bPreWorldCanDelete = PreWorld->CanDelete();
		Status.PreWorldStatusMessage =
			PreWorld->GetStatusMessage();
		switch (PreWorld->GetMode())
		{
		case EAcPreWorldPresentationMode::CharacterList:
			Status.PreWorldMode = TEXT("character_list");
			break;
		case EAcPreWorldPresentationMode::Creating:
			Status.PreWorldMode = TEXT("creating");
			break;
		case EAcPreWorldPresentationMode::Entering:
			Status.PreWorldMode = TEXT("entering");
			break;
		case EAcPreWorldPresentationMode::InWorld:
			Status.PreWorldMode = TEXT("in_world");
			break;
		case EAcPreWorldPresentationMode::Unavailable:
			Status.PreWorldMode = TEXT("unavailable");
			break;
		default:
			Status.PreWorldMode = TEXT("disconnected");
			break;
		}
		const TArray<FAcPreWorldIdentityValue> Identities =
			PreWorld->GetIdentities();
		Status.PreWorldRosterCount = Identities.Num();
		for (const FAcPreWorldIdentityValue& Identity : Identities)
		{
			if (Identity.bDeletedSet)
			{
				++Status.PreWorldDeletedCount;
			}
			else
			{
				++Status.PreWorldActiveCount;
			}
		}
	}
	if (const UAcPreWorldDomain* PreWorldDomain =
			Subsystem.GetPreWorldDomain())
	{
		Status.bPreWorldScreenPresent =
			PreWorldDomain->IsScreenPresent();
	}
}

/** GetMirrorStatus: mirrored/streamed actor counts, the overlay and the legacy view. */
static void AcMirrorStatusFillWorldPresentation(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcObjectMirror* Mirror = Subsystem.GetDomain<UAcObjectMirror>())
	{
		Status.MirroredActors = Mirror->GetMirroredActorCount();
		Mirror->CountMirroredActorKinds(
			Status.RealMeshActors, Status.SkeletalActors, Status.PlaceholderActors);
	}
	if (const UAcWorldStreamer* Streamer = Subsystem.GetDomain<UAcWorldStreamer>())
	{
		Status.TerrainActors = Streamer->GetTerrainActorCount();
		Status.SceneActors = Streamer->GetSceneActorCount();
		Status.SceneryActors = Streamer->GetSceneryActorCount();
		Status.EnvCellActors = Streamer->GetEnvCellActorCount();
	}
	if (const UAcOverlayComposite* Overlay = Subsystem.GetDomain<UAcOverlayComposite>())
	{
		Status.bOverlayPresent = Overlay->IsOverlayPresent();
		Status.bOverlayShellModalActive = Overlay->IsShellModalActive();
		Status.OverlayWidth = static_cast<int32>(Overlay->GetOverlayWidth());
		Status.OverlayHeight = static_cast<int32>(Overlay->GetOverlayHeight());
	}
	if (const UAcLegacyViewDomain* Legacy =
		Subsystem.GetDomain<UAcLegacyViewDomain>())
	{
		Status.bLegacyViewEnabled = Legacy->IsEnabled();
		Status.bLegacyViewProducerReady = Legacy->IsProducerReady();
		Status.LegacyViewReason = Legacy->GetLastReason();
		Status.LegacyViewRequestSeq = static_cast<int32>(Legacy->GetRequestSeq());
		Status.LegacyViewFrameSequence = static_cast<int32>(Legacy->GetFrameSequence());
		Status.LegacyViewWidth = static_cast<int32>(Legacy->GetSourceWidth());
		Status.LegacyViewHeight = static_cast<int32>(Legacy->GetSourceHeight());
		Status.LegacyViewPrewarmCount = static_cast<int32>(Legacy->GetPrewarmCount());
		Status.LegacyViewDroppedFrames = static_cast<int32>(Legacy->GetDroppedFrames());
		Status.LegacyViewFrameAgeMs = Legacy->GetFrameAgeMs();
		Status.LegacyViewFreshFps = Legacy->GetFreshFramesPerSecond();
		Status.LegacyViewEntryP95Ms = Legacy->GetEntryLatencyP95Ms();
		Status.LegacyViewReturnP95Ms = Legacy->GetReturnLatencyP95Ms();
		Status.LegacyViewInputP95Ms = Legacy->GetInputLatencyP95Ms();
		Status.LegacyViewFrameAgeP95Ms = Legacy->GetFrameAgeP95Ms();
		Status.LegacyViewRemasteredCpuP95Ms = Legacy->GetRemasteredCpuP95Ms();
		Status.LegacyViewPerformanceSamples = Legacy->GetPerformanceSampleCount();
		Status.LegacyViewCapability = Legacy->GetCapabilitySummary();
		switch (Legacy->GetMode())
		{
		case EAcLegacyViewMode::WaitingForFreshFrame:
			Status.LegacyViewMode = TEXT("waiting_for_fresh_frame");
			break;
		case EAcLegacyViewMode::Original:
			Status.LegacyViewMode = TEXT("original");
			break;
		default:
			Status.LegacyViewMode = TEXT("remastered");
			break;
		}
	}
	if (const UAcMarkerMirror* Markers = Subsystem.GetDomain<UAcMarkerMirror>())
	{
		Status.MarkerActors = Markers->GetMarkerActorCount();
	}
}

/** GetMirrorStatus: the radar, action bar and vitals HUD domains and the vitals model. */
static void AcMirrorStatusFillHudDomains(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcRadarDomain* Radar = Subsystem.GetDomain<UAcRadarDomain>())
	{
		Status.bRadarPresent = Radar->IsRadarPresent();
		Status.bRadarVisible = Radar->IsRadarVisible();
		Status.RadarClass = Radar->GetResolvedRadarClassPath();
	}
	if (const UAcActionBarDomain* ActionBar = Subsystem.GetDomain<UAcActionBarDomain>())
	{
		Status.bActionBarPresent = ActionBar->IsActionBarPresent();
		Status.bActionBarVisible = ActionBar->IsActionBarVisible();
		Status.ActionBarClass = ActionBar->GetResolvedActionBarClassPath();
	}
	if (const UAcVitalsDomain* Vitals = Subsystem.GetDomain<UAcVitalsDomain>())
	{
		Status.bVitalsPresent = Vitals->IsHudPresent();
		Status.bVitalsVisible = Vitals->IsHudVisible();
		Status.VitalsClass = Vitals->GetResolvedHudClassPath();
	}
	if (const UAcUiModel* Model = Subsystem.GetUiModel())
	{
		const FAcUiVitals& Vitals = Model->GetVitals();
		Status.bVitalsValid = Vitals.bValid;
		Status.VitalsHealthCurrent = Vitals.HealthCurrent;
		Status.VitalsHealthMax = Vitals.HealthMax;
	}
}

/** GetMirrorStatus: the inventory model and the inventory domain. */
static void AcMirrorStatusFillInventory(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcUiInventoryModel* Inventory = Subsystem.GetInventoryModel())
	{
		Status.bInventoryValid = Inventory->IsValid();
		Status.bInventoryComplete = Inventory->IsComplete();
		Status.InventoryFlags = Inventory->GetSnapshotFlags();
		Status.InventoryGeneration = Inventory->GetGeneration();
		Status.InventoryItems = Inventory->GetItemCount();
		Status.InventoryCurrentBurden = Inventory->GetCurrentBurden();
		Status.InventoryMaximumBurden = Inventory->GetMaximumBurden();
		Status.InventoryEquippedItems = Inventory->GetEquippedCount();
		Status.InventoryMainPackFreeSlots = Inventory->GetMainPackFreeSlots();
		Status.InventoryContainerFreeSlots = Inventory->GetContainerFreeSlots();
		FillInventoryTraitStatus(Status, *Inventory);
		const TArray<FAcUiInventoryOperationResult> Results = Inventory->GetRecentOperationResults();
		Status.InventoryOperationResults = Results.Num();
		if (!Results.IsEmpty())
		{
			const FAcUiInventoryOperationResult& Last = Results.Last();
			Status.InventoryLastOperationRequestId = Last.RequestId;
			Status.InventoryLastOperationState = Last.State;
			Status.InventoryLastOperationError = Last.Error;
		}
		Inventory->GetDetailSummary(Status.InventoryDetailsCached,
			Status.InventoryDetailsKnown, Status.InventoryDetailSpells,
			Status.InventoryDetailValueBits, Status.InventoryDetailTextChars);
	}
	if (const UAcInventoryDomain* InventoryDomain = Subsystem.GetDomain<UAcInventoryDomain>())
	{
		Status.bInventoryPresent = InventoryDomain->IsInventoryPresent();
		Status.bInventoryVisible = InventoryDomain->IsInventoryVisible();
		Status.InventoryClass = InventoryDomain->GetResolvedInventoryClassPath();
		Status.InventorySelectedView = static_cast<int32>(InventoryDomain->GetSelectedView());
		const FAcInventoryCompactionStatus Compaction = InventoryDomain->GetCompactionStatus();
		Status.InventoryCompactionState = static_cast<int32>(Compaction.State);
		Status.InventoryCompactionPlanned = Compaction.PlannedOperations;
		Status.InventoryCompactionCompleted = Compaction.CompletedOperations;
		Status.InventoryCompactionMessage = Compaction.Message;
		Status.InventoryContentApplies =
			static_cast<int64>(InventoryDomain->GetInventoryContentApplyCount());
		Status.InventoryContentRebuilds =
			static_cast<int64>(InventoryDomain->GetInventoryContentRebuildCount());
		Status.InventoryDetailOverflow =
			static_cast<int64>(InventoryDomain->GetItemDetailOverflowCount());
		// ADR 0017 P9b2: sample the comparison against the REAL selection (no hard-coded iid). In
		// ordinary use nothing is selected -> 0/0/0; the synthetic assert selects the fixture
		// two-hander first so the gate reflects a real multi-slot comparison.
		if (const UAcUiInventoryModel* CompareModel = Subsystem.GetInventoryModel())
		{
			CompareModel->GetComparisonSummary(InventoryDomain->GetSelectedItemIid(),
				Status.InventoryComparisonOccupants, Status.InventoryComparisonComparable,
				Status.InventoryComparisonWeaponDamageDelta);
		}
	}
}

/** GetMirrorStatus: the character model and the character sheet domain. */
static void AcMirrorStatusFillCharacter(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcCharacterModel* Character = Subsystem.GetCharacterModel())
	{
		Status.bCharacterValid = Character->IsValid();
		Status.bCharacterComplete = Character->IsComplete();
		Status.bCharacterCatalogValid = Character->HasStaticCatalog();
		Status.CharacterModelVersion =
			Character->GetCharacterModelVersion();
		Status.CharacterLevel = Character->GetLevel();
		Status.CharacterAvailableXp = Character->GetAvailableXp();
		Status.CharacterAvailableSkillCredits =
			Character->GetAvailableSkillCredits();
		Status.CharacterSkills = Character->GetSkills().Num();
		Status.CharacterAugmentations = Character->GetAugmentations().Num();
		FAcCharacterStatValue Focus;
		if (Character->FindPrimary(5, Focus))
		{
			Status.CharacterFocusEffective = Focus.EffectiveValue;
		}
	}
	if (const UAcCharacterDomain* CharacterDomain =
		Subsystem.GetDomain<UAcCharacterDomain>())
	{
		Status.bCharacterSheetPresent =
			CharacterDomain->IsCharacterSheetPresent();
		Status.bCharacterSheetVisible =
			CharacterDomain->IsCharacterSheetVisible();
		Status.CharacterSheetClass =
			CharacterDomain->GetResolvedCharacterSheetClassPath();
		Status.CharacterSheetTab =
			CharacterDomain->GetCharacterSheetTab();
		Status.CharacterSheetVisibleRows =
			CharacterDomain->GetCharacterSheetVisibleRows();
		Status.CharacterSheetSelectedRow =
			CharacterDomain->GetCharacterSheetSelectedRow();
		Status.CharacterSheetSearch =
			CharacterDomain->GetCharacterSheetSearchText();
		Status.CharacterSnapshotApplies = static_cast<int64>(
			CharacterDomain->GetSnapshotApplyCount());
		Status.CharacterSheetContentRebuilds = static_cast<int64>(
			CharacterDomain->GetCharacterSheetContentRebuildCount());
		const FVector2D CharacterFrameSize =
			CharacterDomain->GetCharacterSheetFrameSize();
		Status.CharacterSheetWidth = CharacterFrameSize.X;
		Status.CharacterSheetHeight = CharacterFrameSize.Y;
		Status.bCharacterOperationResult =
			CharacterDomain->HasDiagnosticOperationResult();
		if (Status.bCharacterOperationResult)
		{
			Status.CharacterOperation =
				static_cast<int32>(
					CharacterDomain->GetDiagnosticOperation());
			Status.CharacterTerminalState =
				static_cast<int32>(
					CharacterDomain->GetDiagnosticTerminalState());
			Status.CharacterAfterValue =
				static_cast<int32>(
					CharacterDomain->GetDiagnosticAfterValue());
		}
	}
}

/** GetMirrorStatus: the target HUD, chat and UI mod panels. */
static void AcMirrorStatusFillPanels(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcTargetHudDomain* TargetHud = Subsystem.GetDomain<UAcTargetHudDomain>())
	{
		Status.bTargetHudPresent = TargetHud->IsHudPresent();
		Status.TargetHudClass = TargetHud->GetResolvedHudClassPath();
	}
	if (const UAcChatDomain* Chat = Subsystem.GetDomain<UAcChatDomain>())
	{
		Status.bChatPresent = Chat->IsChatPresent();
		Status.bCombatWindowPresent = Chat->IsCombatWindowPresent();
		Status.ChatClass = Chat->GetResolvedChatClassPath();
	}
	if (const UAcUiModDomain* UiMods = Subsystem.GetDomain<UAcUiModDomain>())
	{
		Status.UiModConfigured = UiMods->GetConfiguredModCount();
		Status.UiModLoaded = UiMods->GetLoadedModCount();
		Status.bUiModPresent = UiMods->AreModWidgetsPresent();
		Status.UiModClasses = UiMods->GetLoadedModClassPaths();
		Status.UiModText = UiMods->GetModWidgetText();
	}
}

/** GetMirrorStatus: the UI model's radar, action bar and history state. */
static void AcMirrorStatusFillUiModelState(FAcMirrorStatus& Status,
	const UAcBridgeSubsystem& Subsystem)
{
	if (const UAcUiModel* UiModel = Subsystem.GetDomain<UAcUiModel>())
	{
		const FAcUiRadarState& Radar = UiModel->GetRadar();
		Status.RadarContacts = Radar.Contacts.Num();
		Status.RadarSourceCount = Radar.SourceCount;
		Status.RadarRange = Radar.Range;
		Status.RadarHeadingDegrees = Radar.HeadingDegrees;
		Status.bRadarCoordinatesEnabled = Radar.bCoordinatesEnabled;
		Status.bRadarCoordinatesValid = Radar.bCoordinatesValid;
		Status.RadarCoordinateEastWest = Radar.CoordinateEastWest;
		Status.RadarCoordinateNorthSouth = Radar.CoordinateNorthSouth;
		const FAcUiActionBarState& ActionBar = UiModel->GetActionBar();
		Status.ActionBarPresentation = static_cast<int32>(ActionBar.Presentation);
		Status.ActionBarActiveTab = ActionBar.ActiveTab;
		Status.ActionBarTabCount = ActionBar.Tabs.Num();
		Status.bActionBarCombatValid = ActionBar.bCombatValid;
		Status.bActionBarCombatBuilding = ActionBar.Combat.bBuilding;
		Status.bActionBarCombatRequestHeld = ActionBar.Combat.bRequestHeld;
		Status.bActionBarAutoRepeatOption = ActionBar.Combat.bAutoRepeatOption;
		Status.bActionBarUseChargeOption = ActionBar.Combat.bUseChargeOption;
		Status.ActionBarAttackHeight = ActionBar.Combat.AttackHeight;
		Status.ActionBarPowerBarMode = ActionBar.Combat.PowerBarMode;
		Status.ActionBarDesiredPower = ActionBar.Combat.DesiredPower;
		Status.ActionBarChargePower = ActionBar.Combat.ChargePower;
		Status.ActionBarRequestedPower = ActionBar.Combat.RequestedPower;
		if (ActionBar.Tabs.IsValidIndex(ActionBar.ActiveTab))
		{
			const FAcUiActionBarTab& ActiveTab = ActionBar.Tabs[ActionBar.ActiveTab];
			Status.ActionBarActiveSpellCount = ActiveTab.Spells.Num();
			Status.ActionBarSelectedSpellId = FString::Printf(
				TEXT("0x%08X"), static_cast<uint32>(ActiveTab.SelectedSpellId));
			if (ActiveTab.Spells.Num() > 0)
			{
				Status.ActionBarFirstIconId = FString::Printf(
					TEXT("0x%08X"), static_cast<uint32>(ActiveTab.Spells[0].IconId));
				Status.ActionBarFirstIconPowerLevel = ActiveTab.Spells[0].IconPowerLevel;
				Status.bActionBarFirstSelfTargeted = ActiveTab.Spells[0].bSelfTargeted;
			}
			if (ActiveTab.Spells.Num() > 1)
			{
				Status.ActionBarSecondIconPowerLevel = ActiveTab.Spells[1].IconPowerLevel;
				Status.bActionBarSecondSelfTargeted = ActiveTab.Spells[1].bSelfTargeted;
				Status.ActionBarSecondCooldownRemaining =
					ActiveTab.Spells[1].CooldownRemaining;
			}
		}
		Status.CombatHistoryCount = UiModel->GetRecentCombatHits().Num();
		Status.ChatHistoryCount = UiModel->GetRecentChatMessages().Num();
	}
}

FAcMirrorStatus UAcBridgeToolset::GetMirrorStatus()
{
	FAcMirrorStatus Status;
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	if (Subsystem == nullptr)
	{
		RaiseError(TEXT("mirror subsystem not available."));
		return Status;
	}

	Status.bConnected = Subsystem->IsBridgeConnected();
	Status.bInWorld = Subsystem->WasLastFrameInWorld();
	Status.WorldBackend = Subsystem->GetWorldBackend();
	if (const UAcBridgeInput* Input = Subsystem->GetInputSource())
	{
		Status.GameplayInputRoute = Input->UsesNativeGameplayInput() ? TEXT("native_session") : TEXT("retail_mailbox");
		Status.InventoryActionRoute = Status.GameplayInputRoute;
		Status.CombatActionRoute = Status.GameplayInputRoute;
		Status.CastingActionRoute = Status.GameplayInputRoute;
		Status.VendorActionRoute = Status.GameplayInputRoute;
		Status.TradeActionRoute = Status.GameplayInputRoute;
		bool bCoreMovement = false;
		uint32 LastActionSequence = 0;
		uint32 ForceCorrections = 0;
		Input->GetNativeGameplayStatusForDiagnostics(Status.NativePendingCommands, LastActionSequence, bCoreMovement,
			Status.NativeLastServerDistance, Status.NativeMaximumServerDistance, ForceCorrections);
		Status.NativeLastActionSequence = LastActionSequence;
		Status.PlayerMovementSource = Input->UsesNativeGameplayInput()
			? (bCoreMovement ? TEXT("core") : TEXT("server_pose")) : TEXT("retail");
		Status.NativeForceCorrections = ForceCorrections;
		Status.bInputModalBlocked = Input->IsModalInputBlocked();
		Status.bInputGameplaySuppressed = Input->IsGameplayInputSuppressed();
		Status.InputHeldButtons = Input->GetHeldButtonMaskForDiagnostics();
		Status.InputDigitalReleaseGates = Input->GetDigitalReleaseGateCountForDiagnostics();
		Status.InputAnalogReleaseGates = Input->GetAnalogReleaseGateCountForDiagnostics();
		Status.InputLastActivatedAction = Input->GetLastActivatedActionForDiagnostics().ToString();
		Status.InputActionActivationSerial = Input->GetActionActivationSerialForDiagnostics();
		Status.InputLastConsumedAction = Input->GetLastConsumedActionForDiagnostics().ToString();
		Status.InputActionConsumptionSerial = Input->GetActionConsumptionSerialForDiagnostics();
		Status.InputStaleActionPressDrops = Input->GetStaleActionPressDropsForDiagnostics();
	}
	if (const UWorld* World = GetActiveWorld())
	{
		AcMirrorStatusFillSettings(Status, *World);
	}
	AcMirrorStatusFillPreWorld(Status, *Subsystem);
	Status.SectionName = Subsystem->GetOpenedSectionName();
	Status.FrameIndex = static_cast<int64>(Subsystem->GetLastAcceptedFrameIndex());
	Status.PlayerObjectId = FString::Printf(TEXT("0x%08X"), Subsystem->GetLastPublishedPlayerId());
	Status.PublishedObjects = static_cast<int32>(Subsystem->GetLastPublishedObjectCount());

	AcMirrorStatusFillWorldPresentation(Status, *Subsystem);
	AcMirrorStatusFillHudDomains(Status, *Subsystem);
	AcMirrorStatusFillInventory(Status, *Subsystem);
	AcMirrorStatusFillCharacter(Status, *Subsystem);
	AcMirrorStatusFillPanels(Status, *Subsystem);
	AcMirrorStatusFillUiModelState(Status, *Subsystem);
	return Status;
}

FAcLightingMobilityStatus UAcBridgeToolset::GetLightingMobilityStatus()
{
	FAcLightingMobilityStatus Status;
	if (const IConsoleVariable* NaniteProject =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.ProjectEnabled")))
	{
		Status.bNaniteProjectEnabled = NaniteProject->GetInt() != 0;
	}
	if (const IConsoleVariable* NaniteRuntime =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite")))
	{
		Status.bNaniteRuntimeEnabled = NaniteRuntime->GetInt() != 0;
	}
	Status.bNaniteRenderingEnabled =
		Status.bNaniteProjectEnabled && Status.bNaniteRuntimeEnabled;
	UWorld* World = GetActiveWorld();
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	if (World == nullptr || Subsystem == nullptr)
	{
		RaiseError(TEXT("active world or mirror subsystem not available."));
		return Status;
	}

	if (const UAcObjectMirror* Mirror = Subsystem->GetDomain<UAcObjectMirror>())
	{
		Mirror->CountMirroredActorMobility(Status.StaticMirroredActors, Status.MovableMirroredActors);
		Status.StaticTransformCorrections = static_cast<int64>(
			Mirror->GetStaticPlacementTransformCorrectionCount());
	}

	for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
	{
		const UPrimitiveComponent* Primitive = *It;
		if (Primitive->GetWorld() != World || !Primitive->IsRegistered())
		{
			continue;
		}
		switch (Primitive->Mobility)
		{
		case EComponentMobility::Static:
			++Status.StaticPrimitiveComponents;
			if (Primitive->CastShadow) { ++Status.StaticShadowCasters; }
			break;
		case EComponentMobility::Stationary:
			++Status.StationaryPrimitiveComponents;
			break;
		case EComponentMobility::Movable:
			++Status.MovablePrimitiveComponents;
			if (Primitive->CastShadow) { ++Status.MovableShadowCasters; }
			break;
		default:
			break;
		}
	}

	for (TObjectIterator<UPointLightComponent> It; It; ++It)
	{
		const UPointLightComponent* Light = *It;
		if (Light->GetWorld() == World && Light->IsRegistered() && Light->IsVisible() &&
			Light->Mobility == EComponentMobility::Movable && Light->CastShadows)
		{
			++Status.MovableShadowLocalLights;
		}
	}
	return Status;
}

FString UAcBridgeToolset::SetHarnessSection(const FString& SectionName)
{
	if (GEditor != nullptr && GEditor->PlayWorld != nullptr)
	{
		return TEXT("error: stop PIE before changing the harness section");
	}
	if (!SectionName.IsEmpty() && !SectionName.Contains(TEXT("Harness")))
	{
		return TEXT("error: section name must contain Harness");
	}
	FPlatformMisc::SetEnvironmentVar(TEXT("AC_BRIDGE_TEST_SECTION"), *SectionName);
	return SectionName.IsEmpty()
		? TEXT("cleared AC_BRIDGE_TEST_SECTION")
		: FString::Printf(TEXT("AC_BRIDGE_TEST_SECTION=%s"), *SectionName);
}

FString UAcBridgeToolset::GetHarnessSection()
{
	return FPlatformMisc::GetEnvironmentVariable(TEXT("AC_BRIDGE_TEST_SECTION"));
}

FString UAcBridgeToolset::GetLocalAccountScope()
{
	// The same resolution every local store runs (it reads this process's environment).
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	return Scope.bWritable ? Scope.Token : FString();
}

FString UAcBridgeToolset::AssertMirrorState(
	int32 ExpectedPublishedObjects,
	int32 ExpectedMirroredActors,
	int32 ExpectedTerrainActors,
	int32 ExpectedEnvCellActors,
	int32 ExpectedMarkerActors,
	int32 ExpectedOverlayWidth,
	int32 ExpectedOverlayHeight)
{
	const FAcMirrorStatus Status = GetMirrorStatus();
	TArray<FString> Errors;
	if (!Status.bConnected)
	{
		Errors.Add(TEXT("bridge is not connected"));
	}
	if (!Status.bInWorld)
	{
		Errors.Add(TEXT("last frame is not in-world"));
	}
	auto Check = [&Errors](const TCHAR* Label, int32 Expected, int32 Actual)
	{
		if (Expected >= 0 && Expected != Actual)
		{
			Errors.Add(FString::Printf(TEXT("%s expected %d, got %d"), Label, Expected, Actual));
		}
	};
	Check(TEXT("published objects"), ExpectedPublishedObjects, Status.PublishedObjects);
	Check(TEXT("mirrored actors"), ExpectedMirroredActors, Status.MirroredActors);
	Check(TEXT("terrain actors"), ExpectedTerrainActors, Status.TerrainActors);
	Check(TEXT("envcell actors"), ExpectedEnvCellActors, Status.EnvCellActors);
	Check(TEXT("marker actors"), ExpectedMarkerActors, Status.MarkerActors);
	Check(TEXT("overlay width"), ExpectedOverlayWidth, Status.OverlayWidth);
	Check(TEXT("overlay height"), ExpectedOverlayHeight, Status.OverlayHeight);
	if (!Errors.IsEmpty())
	{
		const FString Message = FString::Join(Errors, TEXT("; "));
		RaiseError(Message);
		return FString::Printf(TEXT("FAIL: %s"), *Message);
	}
	return FString::Printf(TEXT("PASS: frame %lld, %d mirrored actors"),
		Status.FrameIndex, Status.MirroredActors);
}

FString UAcBridgeToolset::AssertMirroredActor(
	const FString& ObjectId,
	const FString& ExpectedPlaybackAnimId,
	int64 ExpectedPlaybackSeq)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	const UAcObjectMirror* Mirror = Subsystem ? Subsystem->GetDomain<UAcObjectMirror>() : nullptr;
	if (Mirror == nullptr)
	{
		RaiseError(TEXT("object mirror domain not available."));
		return TEXT("FAIL: object mirror domain not available");
	}
	const uint32 Id = static_cast<uint32>(FCString::Strtoui64(*ObjectId, nullptr, 0));
	if (Mirror->FindMirroredActor(Id) == nullptr)
	{
		const FString Message = FString::Printf(TEXT("no mirrored actor for object 0x%08X"), Id);
		RaiseError(Message);
		return FString::Printf(TEXT("FAIL: %s"), *Message);
	}
	uint32 PlaybackAnimId = 0, PlaybackSeq = 0;
	const UAcCharacterPresentationDomain* CharacterPresentation =
		Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	if (CharacterPresentation == nullptr ||
		!CharacterPresentation->GetAppliedPlayback(Id, PlaybackAnimId, PlaybackSeq))
	{
		const FString Message = FString::Printf(TEXT("object 0x%08X has no applied raw playback (initial carrier or detached rig)"), Id);
		RaiseError(Message);
		return FString::Printf(TEXT("FAIL: %s"), *Message);
	}
	TArray<FString> Errors;
	if (!ExpectedPlaybackAnimId.IsEmpty())
	{
		const uint32 Expected = static_cast<uint32>(FCString::Strtoui64(*ExpectedPlaybackAnimId, nullptr, 0));
		if (Expected != PlaybackAnimId)
		{
			Errors.Add(FString::Printf(TEXT("anim expected 0x%08X, got 0x%08X"), Expected, PlaybackAnimId));
		}
	}
	if (ExpectedPlaybackSeq >= 0 && static_cast<uint32>(ExpectedPlaybackSeq) != PlaybackSeq)
	{
		Errors.Add(FString::Printf(TEXT("playback_seq expected %lld, got %u"), ExpectedPlaybackSeq, PlaybackSeq));
	}
	if (!Errors.IsEmpty())
	{
		const FString Message = FString::Join(Errors, TEXT("; "));
		RaiseError(Message);
		return FString::Printf(TEXT("FAIL: %s"), *Message);
	}
	return FString::Printf(TEXT("PASS: object 0x%08X anim 0x%08X playback_seq %u"),
		Id, PlaybackAnimId, PlaybackSeq);
}

AActor* UAcBridgeToolset::GetActorForObjectId(const FString& ObjectId)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	if (Subsystem == nullptr)
	{
		RaiseError(TEXT("mirror subsystem not available."));
		return nullptr;
	}
	const UAcObjectMirror* Mirror = Subsystem->GetDomain<UAcObjectMirror>();
	if (Mirror == nullptr)
	{
		RaiseError(TEXT("object mirror domain not available."));
		return nullptr;
	}

	const uint32 Id = static_cast<uint32>(FCString::Strtoui64(*ObjectId, nullptr, 0)); // base 0: 0x-hex or decimal
	AActor* Actor = Mirror->FindMirroredActor(Id);
	if (Actor == nullptr)
	{
		RaiseError(FString::Printf(TEXT("no mirrored actor for object 0x%08X"), Id));
	}
	return Actor;
}

FTransform UAcBridgeToolset::GetFollowCamera()
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	if (Subsystem == nullptr)
	{
		RaiseError(TEXT("mirror subsystem not available."));
		return FTransform::Identity;
	}
	AActor* Camera = Subsystem->GetFollowCameraActor();
	if (Camera == nullptr)
	{
		RaiseError(TEXT("follow camera not active (no local player mirrored yet)."));
		return FTransform::Identity;
	}
	return Camera->GetActorTransform();
}

FString UAcBridgeToolset::SpawnTestMarkers()
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	if (Subsystem == nullptr)
	{
		RaiseError(TEXT("mirror subsystem not available (PIE must be running)."));
		return TEXT("no subsystem");
	}
	if (Subsystem->GetFollowCameraActor() == nullptr)
	{
		RaiseError(TEXT("follow camera not active (enter the world in PIE first)."));
		return TEXT("no camera");
	}
	UAcMarkerMirror* Markers = Subsystem->GetDomain<UAcMarkerMirror>();
	if (Markers == nullptr)
	{
		RaiseError(TEXT("marker mirror domain not available."));
		return TEXT("no marker domain");
	}
	Markers->DebugSpawnTestMarkers();
	return TEXT("spawned test markers for all 7 shapes in front of the camera");
}

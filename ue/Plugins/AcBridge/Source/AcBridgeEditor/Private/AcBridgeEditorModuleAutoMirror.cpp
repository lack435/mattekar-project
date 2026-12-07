#include "AcBridgeEditorModule.h"
#include "AcBridgeEditorModuleInternal.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeToolset.h"
#include "AcInventoryDomain.h"
#include "AcMapModel.h"
#include "AcMapP5ProbeWindow.h"
#include "AcMapSurface.h"
#include "AcMapWindow.h"
#include "AcUiModel.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarGameViewportClient.h"
#include "MattekarMapSubsystem.h"
#include "MattekarPlayerSettings.h"

#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "LevelEditorSubsystem.h"
#include "UObject/UObjectIterator.h"

/**
 * The settings probes need a dirty draft, so they preview a UI Scale the player has not saved: 150%, or 125% on a
 * machine already at 150%, where previewing 150% changes nothing and Settings never closes (#6584).
 */
static float AutoMirrorPreviewUiScale()
{
	return FMath::IsNearlyEqual(UMattekarPlayerSettings::Get()->GetUiScale(), 1.5f) ? 1.25f : 1.5f;
}

void FAcBridgeEditorModule::TickAutoMirrorAssertion()
{
	if (AutoMirrorAssertMode.IsEmpty())
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < AutoMirrorAssertNextCheck)
	{
		return;
	}
	AutoMirrorAssertNextCheck = Now + 0.25;
	if (GEditor != nullptr && GEditor->PlayWorld == nullptr)
	{
		// PIE not up: keep retrying, but against an ABSOLUTE deadline. Resetting the
		// assert deadline per retry made the FAIL branch unreachable when PIE never
		// starts, breaking the "exactly one PASS/FAIL marker" contract.
		if (Now >= AutoMirrorPieDeadline)
		{
			// The assert deadline arms when the PIE world first appears, so an armed deadline means PIE
			// came up and has since gone, not that it never started.
			UE_LOG(LogAcBridgeHarness, Error,
				TEXT("AC_HARNESS_ASSERT FAIL mode=%s reason=%s"),
				*AutoMirrorAssertMode,
				bAutoMirrorDeadlineArmed ? TEXT("pie_ended") : TEXT("pie_never_started"));
			AutoMirrorAssertMode.Reset();
			return;
		}
		if (Now >= AutoMirrorPlayRetry)
		{
			if (ULevelEditorSubsystem* LevelEditor =
				GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
			{
				LevelEditor->EditorRequestBeginPlay();
			}
			AutoMirrorPlayRetry = Now + 2.0;
		}
		return;
	}
	if (!bAutoMirrorDeadlineArmed)
	{
		bAutoMirrorDeadlineArmed = true;
		AutoMirrorAssertDeadline = Now +
			(AutoMirrorAssertMode.Equals(TEXT("live"), ESearchCase::IgnoreCase)
				? 90.0 : 60.0);
	}
	const FAcMirrorStatus Status = UAcBridgeToolset::GetMirrorStatus();
	const bool bBaseReady = Status.bConnected && Status.bInWorld &&
		Status.PublishedObjects > 0 && Status.MirroredActors > 0;
	UWorld* MapWorld = GEditor != nullptr ? GEditor->PlayWorld : nullptr;
	UGameInstance* MapGameInstance = MapWorld != nullptr
		? MapWorld->GetGameInstance() : nullptr;
	UMattekarMapSubsystem* MapSubsystem = MapGameInstance != nullptr
		? MapGameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
	if (bBaseReady && MapSubsystem != nullptr &&
		AutoMirrorAssertMode.Equals(TEXT("synthetic"), ESearchCase::IgnoreCase) &&
		!MapSubsystem->IsMapOpen())
	{
		MapSubsystem->OpenMap();
	}
	UAcMapModel* MapModel = MapSubsystem != nullptr
		? MapSubsystem->GetMapModel() : nullptr;
	FAcMapPlayerState RawMapState;
	uint32 RawBridgeEpoch = 0;
	UAcBridgeSubsystem* MapBridge = MapWorld != nullptr
		? MapWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	FAcBridgeReader* MapReader = MapBridge != nullptr ? MapBridge->GetReader() : nullptr;
	const bool bRawMapRead = MapReader != nullptr &&
		MapReader->ReadMapPlayer(RawMapState);
	if (MapReader != nullptr)
	{
		MapReader->GetBridgeEpoch(RawBridgeEpoch);
	}
	const bool bMapReady = MapSubsystem != nullptr && MapModel != nullptr &&
		MapSubsystem->IsSessionInWorld() && MapSubsystem->IsMapOpen() &&
		MapModel->HasPlayerPosition() && MapModel->IsPlayerCoordinateQueryValid() &&
		FMath::IsNearlyEqual(MapModel->GetPlayerCoordinateEastWest(), 1.25) &&
		FMath::IsNearlyEqual(MapModel->GetPlayerCoordinateNorthSouth(), -2.5);
	if (bMapReady && !bAutoMapPointerProbeSubmitted)
	{
		RunAutoMirrorMapPointerProbe(*MapSubsystem);
	}
	if (bMapReady && MapModel->IsReady() && !bAutoMapMarkerProbeSubmitted)
	{
		// A probe still waiting on the map window's geometry holds the verdict back, but never past the
		// assert deadline: the FAIL below must still come, or the run ends with no marker at all (#6584).
		if (RunAutoMirrorMapMarkerProbe(*MapSubsystem) && Now < AutoMirrorAssertDeadline)
		{
			return;
		}
	}
	if (bBaseReady && !bAutoCursorProbeSubmitted)
	{
		RunAutoMirrorCursorProbe();
	}
	bool bPass = bBaseReady;
	if (AutoMirrorAssertMode.Equals(TEXT("synthetic"), ESearchCase::IgnoreCase))
	{
		bPass = EvaluateAutoMirrorSyntheticAssert(Status, Now, bBaseReady, bMapReady);
	}
	else if (AutoMirrorAssertMode.Equals(TEXT("live"), ESearchCase::IgnoreCase))
	{
		bPass = EvaluateAutoMirrorLiveAssert(Status, Now, bBaseReady);
	}
	if (Status.bInWorld)
	{
		bPass = bPass && bAutoCursorProbeSubmitted && bAutoCursorProbePassed;
	}
	if (bPass)
	{
		LogAutoMirrorAssertPass(Status, Now, MapSubsystem, MapModel);
		AutoMirrorAssertMode.Reset();
		return;
	}
	if (Now >= AutoMirrorAssertDeadline)
	{
		LogAutoMirrorAssertFail(Status, Now, MapSubsystem, MapModel,
			RawMapState, RawBridgeEpoch, bRawMapRead);
		AutoMirrorAssertMode.Reset();
	}
}

void FAcBridgeEditorModule::RunAutoMirrorMapPointerProbe(
	UMattekarMapSubsystem& MapSubsystem)
{
	bAutoMapPointerProbeSubmitted = true;
	const bool bRegisteredBefore =
		MapSubsystem.IsMapPointerBlockingRegistered();
	MapSubsystem.SetMapPointerGestureActive(true);
	const bool bInputActiveBefore = MapSubsystem.IsMapPointerGestureActive();
	MapSubsystem.SetPresentationAllowed(false);
	const bool bRemovedSynchronously =
		!MapSubsystem.IsMapPointerBlockingRegistered();
	const bool bInputClearedSynchronously =
		!MapSubsystem.IsMapPointerGestureActive();
	MapSubsystem.SetPresentationAllowed(true);
	const bool bRestoredSynchronously =
		MapSubsystem.IsMapPointerBlockingRegistered();
	bAutoMapPointerProbePassed = bRegisteredBefore &&
		bInputActiveBefore && bRemovedSynchronously &&
		bInputClearedSynchronously && bRestoredSynchronously;
	if (bAutoMapPointerProbePassed)
	{
		UE_LOG(LogAcBridgeHarness, Display,
			TEXT("AC_HARNESS_MAP_POINTER before=1 input=1 removed=1 cleared=1 restored=1"));
	}
	else
	{
		UE_LOG(LogAcBridgeHarness, Error,
			TEXT("AC_HARNESS_MAP_POINTER before=%d input=%d removed=%d cleared=%d restored=%d"),
			bRegisteredBefore ? 1 : 0, bInputActiveBefore ? 1 : 0,
			bRemovedSynchronously ? 1 : 0,
			bInputClearedSynchronously ? 1 : 0,
			bRestoredSynchronously ? 1 : 0);
	}
}

bool FAcBridgeEditorModule::RunAutoMirrorMapMarkerProbe(
	UMattekarMapSubsystem& MapSubsystem)
{
	FString SlateResult;
	FString AccessibilityResult;
	const bool bWindowProbesPassed = MapSubsystem.RunWindowAcceptanceProbes(
		SlateResult, AccessibilityResult);
	if (!bWindowProbesPassed &&
		(SlateResult.StartsWith(TEXT("not_ready")) ||
			AccessibilityResult.StartsWith(TEXT("not_ready"))))
	{
		if (!bAutoMapMarkerProbeNotReadyLogged)
		{
			bAutoMapMarkerProbeNotReadyLogged = true;
			UE_LOG(LogAcBridgeHarness, Warning,
				TEXT("AC_HARNESS_MAP_MARKER_NOT_READY slate=\"%s\" access=\"%s\""),
				*SlateResult, *AccessibilityResult);
		}
		return true;
	}
	const bool bSlatePointerPassed = bWindowProbesPassed;
	const bool bAccessibilityPassed = bWindowProbesPassed;
	bAutoMapMarkerProbeSubmitted = true;
	const int32 BaselineCount = MapSubsystem.GetPersonalMarkerCount();
	FString Diagnostic;
	FString CreatedId;
	const bool bCreated = MapSubsystem.CreatePersonalMarkerAtCoordinates(
		12.5, -34.5, TEXT("P5 synthetic marker"), TEXT("marker acceptance probe"),
		TEXT("pin"), TEXT("gold"), CreatedId, Diagnostic);
	FAcMapMarkerRecord Created;
	const bool bSelectedAfterCreate = bCreated && !CreatedId.IsEmpty() &&
		MapSubsystem.GetPersonalMarker(CreatedId, Created) &&
		FMath::IsNearlyEqual(Created.EastWest, 12.5) &&
		FMath::IsNearlyEqual(Created.NorthSouth, -34.5);
	const bool bUpdated = bSelectedAfterCreate &&
		MapSubsystem.UpdatePersonalMarker(CreatedId, TEXT("P5 synthetic marker updated"),
			TEXT("updated marker acceptance probe"),
			TEXT("star"), TEXT("violet"), Diagnostic);
	FAcMapMarkerRecord Updated;
	const bool bSelectedAfterUpdate = bUpdated &&
		MapSubsystem.GetPersonalMarker(CreatedId, Updated);
	const bool bUpdatePersisted = bSelectedAfterUpdate && Updated.Id == Created.Id &&
		Updated.Name == TEXT("P5 synthetic marker updated") &&
		Updated.Note == TEXT("updated marker acceptance probe") &&
		Updated.IconKey == TEXT("star") && Updated.ColorKey == TEXT("violet");
	FMattekarMapPoiFeature DragFeature;
	DragFeature.Id = Updated.Id;
	DragFeature.Normalized = Updated.Normalized;
	DragFeature.Count = 1;
	DragFeature.Origin = EAcMapPoiOrigin::Personal;
	const FVector2D DragTarget(
		FMath::Clamp(Updated.Normalized.X +
			(Updated.Normalized.X < 0.99 ? 0.005 : -0.005), 0.0, 1.0),
		FMath::Clamp(Updated.Normalized.Y +
			(Updated.Normalized.Y < 0.99 ? 0.005 : -0.005), 0.0, 1.0));
	const bool bDragStarted = bUpdatePersisted &&
		MapSubsystem.BeginPersonalMarkerDrag(DragFeature, /*GrabbedAt*/ DragFeature.Normalized);
	if (bDragStarted)
	{
		MapSubsystem.PreviewPersonalMarkerDrag(DragTarget);
	}
	const bool bDragCommitted = bDragStarted &&
		MapSubsystem.FinishPersonalMarkerDrag(true, Diagnostic);
	FAcMapMarkerRecord Moved;
	const bool bMovePersisted = bDragCommitted &&
		MapSubsystem.GetSelectedPersonalMarker(Moved) &&
		Moved.Id == Created.Id && Moved.Normalized.Equals(DragTarget, 1.0e-6);
	const bool bDeleted = bSelectedAfterCreate &&
		MapSubsystem.DeletePersonalMarker(CreatedId, Diagnostic);
	const bool bCountRestored =
		MapSubsystem.GetPersonalMarkerCount() == BaselineCount;
	FString FallbackResult;
	const bool bFallbackPassed = MapSubsystem.RunConfiguredWindowFallbackProbe(
		UAcMapP5ProbeWindow::StaticClass(), FallbackResult);
	bAutoMapMarkerProbePassed = bCreated && bUpdatePersisted &&
		bMovePersisted && bDeleted && bCountRestored && bSlatePointerPassed &&
		bAccessibilityPassed && bFallbackPassed;
	if (bAutoMapMarkerProbePassed)
	{
		UE_LOG(LogAcBridgeHarness, Display,
			TEXT("AC_HARNESS_MAP_MARKER create=1 update=1 move=1 delete=1 count=1 %s %s %s"),
			*SlateResult, *AccessibilityResult, *FallbackResult);
	}
	else
	{
		UE_LOG(LogAcBridgeHarness, Error,
			TEXT("AC_HARNESS_MAP_MARKER create=%d update=%d move=%d delete=%d count=%d slate=%d access=%d fallback=%d diagnostic=\"%s\" slate_result=\"%s\" access_result=\"%s\" fallback_result=\"%s\""),
			bCreated ? 1 : 0, bUpdatePersisted ? 1 : 0, bMovePersisted ? 1 : 0,
			bDeleted ? 1 : 0, bCountRestored ? 1 : 0,
			bSlatePointerPassed ? 1 : 0, bAccessibilityPassed ? 1 : 0,
			bFallbackPassed ? 1 : 0, *Diagnostic, *SlateResult,
			*AccessibilityResult, *FallbackResult);
	}
	return false;
}

void FAcBridgeEditorModule::RunAutoMirrorCursorProbe()
{
	UWorld* PlayWorld = GEditor != nullptr ? GEditor->PlayWorld : nullptr;
	UMattekarGameViewportClient* Viewport = PlayWorld != nullptr
		? Cast<UMattekarGameViewportClient>(PlayWorld->GetGameViewport()) : nullptr;
	UGameInstance* GameInstance = PlayWorld != nullptr
		? PlayWorld->GetGameInstance() : nullptr;
	UMattekarCursorSubsystem* Cursor = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
	if (Viewport != nullptr && Cursor != nullptr)
	{
		FString CursorResult;
		bAutoCursorProbeSubmitted = true;
		bAutoCursorProbePassed = Cursor->RunCertification(
			*Viewport, CursorResult);
	}
}

bool FAcBridgeEditorModule::EvaluateAutoMirrorSyntheticAssert(
	const FAcMirrorStatus& Status, double Now, bool bBaseReady, bool bMapReady)
{
	bool bPass = bBaseReady;
	if (bBaseReady && !bAutoSettingsProbeSubmitted)
	{
		bAutoSettingsProbeSubmitted =
			UAcBridgeToolset::ControlSettings(
				TEXT("open"), TEXT("Accessibility"), TEXT("TextScale")) == TEXT("OK");
	}
	if (bAutoSettingsProbeSubmitted && Status.bSettingsMenuPresent &&
		Status.bSettingsPageVisible &&
		Status.SettingsCategory == TEXT("Accessibility") &&
		!Status.bSettingsNativeFallback &&
		Status.SettingsWidgetClass ==
			TEXT("/AcBridge/UI/WBP_AcSettings.WBP_AcSettings_C") &&
		!bAutoSettingsScalePreviewed)
	{
		bAutoSettingsScalePreviewed =
			UAcBridgeToolset::ControlSettings(
				TEXT("ui_scale"), TEXT(""), TEXT(""), AutoMirrorPreviewUiScale()) == TEXT("OK");
	}
	const bool bSettingsProbeReady =
		bAutoSettingsProbeSubmitted && bAutoSettingsScalePreviewed &&
		Status.bSettingsMenuPresent && Status.bSettingsPageVisible &&
		Status.bSettingsDirty && Status.SettingsCategory == TEXT("Accessibility") &&
		!Status.bSettingsNativeFallback;
	if (bSettingsProbeReady)
	{
		bAutoSettingsResolvedObserved = true;
	}
	if (bSettingsProbeReady && !bAutoSettingsScreenshotRequested)
	{
		UAcBridgeToolset::ExecConsole(
			TEXT("ac.Screenshot ui adr0021-p1-settings-scale-preview"));
		bAutoSettingsScreenshotRequested = true;
		AutoSettingsScreenshotDeadline = Now + 1.0;
	}
	if (bSettingsProbeReady && bAutoSettingsScreenshotRequested &&
		Now >= AutoSettingsScreenshotDeadline &&
		!bAutoSettingsClosed)
	{
		bAutoSettingsClosed =
			UAcBridgeToolset::ControlSettings(
				TEXT("close"), TEXT(""), TEXT("")) == TEXT("OK");
	}
	const bool bActionBarShellReady = Status.bActionBarPresent && Status.bActionBarVisible &&
		Status.ActionBarClass == TEXT("/Script/AcBridge.AcActionBarWidget");
	const bool bSpellActionBarReady = bActionBarShellReady &&
		Status.ActionBarPresentation == 3 && Status.ActionBarActiveTab == 0 &&
		Status.ActionBarTabCount == 8 && Status.ActionBarActiveSpellCount == 2 &&
		Status.ActionBarSelectedSpellId == TEXT("0x00000031") &&
		Status.ActionBarFirstIconId == TEXT("0x060029C7") &&
		Status.ActionBarFirstIconPowerLevel == 1 &&
		Status.ActionBarSecondIconPowerLevel == 8 &&
		Status.bActionBarFirstSelfTargeted &&
		Status.bActionBarSecondSelfTargeted &&
		FMath::IsNearlyEqual(Status.ActionBarSecondCooldownRemaining, 12.5f);
	const bool bCombatActionBarReady = bActionBarShellReady &&
		Status.ActionBarPresentation == 1 && Status.bActionBarCombatValid &&
		Status.ActionBarAttackHeight == 1 && Status.ActionBarPowerBarMode == 1 &&
		Status.bActionBarCombatBuilding && Status.bActionBarCombatRequestHeld &&
		Status.bActionBarAutoRepeatOption && Status.bActionBarUseChargeOption &&
		FMath::IsNearlyEqual(Status.ActionBarDesiredPower, 0.35f) &&
		FMath::IsNearlyEqual(Status.ActionBarChargePower, 0.78f) &&
		FMath::IsNearlyEqual(Status.ActionBarRequestedPower, 0.35f) &&
		Status.ActionBarChargePower > Status.ActionBarDesiredPower;
	const bool bActionBarReady = bSpellActionBarReady || bCombatActionBarReady;
	const bool bCharacterSheetDefaultReady =
		Status.bCharacterSheetPresent &&
		!Status.bCharacterSheetVisible &&
		Status.CharacterSheetClass ==
			TEXT("/Script/AcBridge.AcCharacterSheetWidget");
	if (bCharacterSheetDefaultReady &&
		!bAutoCharacterSheetProbeSubmitted)
	{
		bAutoCharacterSheetDefaultObserved = true;
		bAutoCharacterSheetProbeSubmitted =
			UAcBridgeToolset::ConfigureCharacterSheetPresentation(
				true, 2, TEXT("Alchemy")).StartsWith(TEXT("OK:"));
	}
	const bool bCharacterSheetProbeReady =
		bAutoCharacterSheetDefaultObserved &&
		bAutoCharacterSheetProbeSubmitted &&
		Status.bCharacterSheetPresent &&
		Status.bCharacterSheetVisible &&
		Status.CharacterSheetTab == 2 &&
		Status.CharacterSheetSearch == TEXT("Alchemy") &&
		Status.CharacterSheetVisibleRows > 0 &&
		Status.CharacterSheetSelectedRow > 0;
	if (bCharacterSheetProbeReady &&
		!bAutoCharacterSheetScreenshotRequested)
	{
		UAcBridgeToolset::ExecConsole(
			TEXT("ac.Screenshot ui adr0018-p1-character-sheet"));
		bAutoCharacterSheetScreenshotRequested = true;
	}
	if (bCharacterSheetProbeReady &&
		bAutoCharacterSheetScreenshotRequested &&
		!bAutoCharacterIdleBaselineCaptured)
	{
		bAutoCharacterIdleBaselineCaptured = true;
		AutoCharacterIdleDeadline = Now + 1.0;
		AutoCharacterIdleSnapshotApplies =
			Status.CharacterSnapshotApplies;
		AutoCharacterIdleContentRebuilds =
			Status.CharacterSheetContentRebuilds;
	}
	const bool bCharacterIdleReady =
		bAutoCharacterIdleBaselineCaptured &&
		Now >= AutoCharacterIdleDeadline &&
		Status.CharacterSnapshotApplies ==
			AutoCharacterIdleSnapshotApplies &&
		Status.CharacterSheetContentRebuilds ==
			AutoCharacterIdleContentRebuilds;
	// ADR 0017 P9a: the inventory equivalent. Before the content-rebuild gate
	// every published snapshot recreated every slot, so this counter could not
	// have held still -- which is exactly why the P9 "no hover-latency
	// regression" gate was unfalsifiable.
	if (Status.bInventoryValid && Status.bInventoryComplete &&
		!bAutoInventoryIdleBaselineCaptured)
	{
		bAutoInventoryIdleBaselineCaptured = true;
		AutoInventoryIdleDeadline = Now + 1.0;
		AutoInventoryIdleContentApplies = Status.InventoryContentApplies;
		AutoInventoryIdleContentRebuilds = Status.InventoryContentRebuilds;
		// Drive a real same-key ApplyModel so the delta below has something to
		// observe. Opening the window re-applies the model without changing
		// anything the grids render, which is precisely the case the gate
		// exists to make cheap -- and it is a genuine user path, not a
		// fabricated event. Closing again restores the profile's expected
		// hidden state.
		if (UWorld* AssertWorld = GEditor != nullptr
			? GEditor->PlayWorld : nullptr)
		{
			if (UAcBridgeSubsystem* Bridge =
				AssertWorld->GetSubsystem<UAcBridgeSubsystem>())
			{
				if (UAcInventoryDomain* Inventory = Bridge->GetInventoryDomain())
				{
					Inventory->SetInventoryVisible(true);
					Inventory->SetInventoryVisible(false);
				}
			}
		}
	}
	// The claim is "ApplyModel ran more often than it rebuilt". ApplyModel is
	// driven by window toggles, widget construction, palette refreshes and local
	// annotation edits as well as by snapshots, so applies exceeding rebuilds is
	// the gate doing real work.
	//
	// It is deliberately NOT "a snapshot arrived without a rebuild": the live
	// bridge memcmps the inventory snapshot and skips publishing when nothing
	// changed (PublishInventoryV41), so that event does not occur in production
	// and asserting it would have measured a fiction. An earlier version of this
	// test forced an unchanged republish into the synthetic publisher to make it
	// observable, which is exactly the wrong way round.
	const bool bInventoryIdleReady =
		bAutoInventoryIdleBaselineCaptured &&
		Now >= AutoInventoryIdleDeadline &&
		Status.InventoryContentApplies >
			AutoInventoryIdleContentApplies &&
		Status.InventoryContentRebuilds ==
			AutoInventoryIdleContentRebuilds;
	// ADR 0017 P9b2: once all four appraisals are ingested (the two-hander, its two
	// occupants, and the fixture's own Pyreal appraisal on the delayed UI-event path),
	// select the two-hander through the production selection path so the mirror samples the
	// real comparison. Gating on DetailsCached waits for the DELAYED appraisals, which the
	// reader's first-read seq baseline would otherwise drop.
	if (Status.InventoryDetailsCached >= 4 && !bAutoInventoryComparisonSelected)
	{
		bAutoInventoryComparisonSelected =
			UAcBridgeToolset::SelectSyntheticComparisonItem();
	}
	bPass = bBaseReady && bMapReady && bAutoMapPointerProbePassed &&
		bAutoMapMarkerProbePassed &&
		bAutoSettingsResolvedObserved && bAutoSettingsClosed &&
		bAutoSettingsScreenshotRequested &&
		Status.SectionName.Contains(TEXT("Harness")) &&
		Status.bPreWorldModelPresent &&
		Status.bPreWorldConnected && Status.bPreWorldValid &&
		!Status.bPreWorldStale &&
		Status.PreWorldMode == TEXT("in_world") &&
		Status.PreWorldGeneration == 2 &&
		Status.PreWorldRosterCount == 0 &&
		Status.PreWorldActiveCount == 0 &&
		Status.PreWorldDeletedCount == 0 &&
		!Status.bPreWorldScreenPresent &&
		!Status.bPreWorldCanCreate &&
		!Status.bPreWorldCanDelete &&
		Status.bInventoryPresent && !Status.bInventoryVisible &&
		Status.InventoryClass == TEXT("/Script/AcBridge.AcInventoryWidget") &&
		Status.bInventoryValid && Status.bInventoryComplete &&
		Status.InventoryGeneration == 1 && Status.InventoryItems == 7 &&
		Status.InventoryEquippedItems == 3 &&
		Status.InventoryMainPackFreeSlots == 100 &&
		Status.InventoryContainerFreeSlots == 48 &&
		// v102: the synthetic player is Aluvian with the blue and yellow sigils unlocked,
		// so reader -> domain -> model carries both traits end to end.
		Status.bInventoryHeritageKnown && Status.InventoryHeritageGroup == 1 &&
		Status.bInventoryAetheriaKnown && Status.InventoryAetheriaBitfield == 3 &&
		// ADR 0017 P9b1: the synthetic region seeds one appraised item on the v60
		// detail channel (player_epoch 1, all groups KNOWN, three spells, slots
		// 0..10 present). Gating on the ingested summary makes "the UE reader
		// consumes the detail channel" an assertion, not a thing once watched.
		// ADR 0017 P9b2: the sword's v60 detail plus the delayed appraisal halves for the
		// sword, shield, and two-hander, plus the fixture's own pre-existing appraisal for
		// the Pyreal (a non-wielded direct item) -> FOUR cached, all KNOWN. The Pyreal
		// appraisal is delivered because the tail now cycles appraisals; being non-wielded
		// it can never be an occupant, so it proves an unsolicited appraisal is ingested
		// WITHOUT polluting the comparison. Spells/values/text stay the sword's alone
		// (appraisals carry no v60 values/spells/text). The comparison is sampled against
		// the REAL selection (the auto-assert selected the two-hander): 2 occupants (melee +
		// shield, NOT the non-intersecting ring), 1 comparable (only the melee shares a
		// present weapon stat), and a +8 weapon-damage delta (20 - 12) -- intersection,
		// presence-gating, and arithmetic together.
		Status.InventoryDetailsCached == 4 &&
		Status.InventoryDetailsKnown == 4 &&
		Status.InventoryDetailSpells == 3 &&
		Status.InventoryDetailValueBits == 0x7FF &&
		Status.InventoryDetailTextChars == 47 &&
		Status.InventoryDetailOverflow == 0 &&
		bAutoInventoryComparisonSelected &&
		Status.InventoryComparisonOccupants == 2 &&
		Status.InventoryComparisonComparable == 1 &&
		Status.InventoryComparisonWeaponDamageDelta == 8 &&
		Status.bCharacterValid && Status.bCharacterComplete &&
		Status.bCharacterCatalogValid &&
		Status.CharacterModelVersion == 3 &&
		Status.CharacterLevel == 42 &&
		Status.CharacterAvailableXp == 1250000 &&
		Status.CharacterAvailableSkillCredits == 8 &&
		Status.CharacterSkills == 54 &&
		Status.CharacterAugmentations == 41 &&
		Status.CharacterFocusEffective == 130 &&
		bCharacterSheetProbeReady &&
		bAutoCharacterSheetScreenshotRequested &&
		Status.CharacterSheetWidth > 0.0f &&
		Status.CharacterSheetHeight > 0.0f &&
		bCharacterIdleReady &&
		bInventoryIdleReady &&
		Status.bCharacterOperationResult &&
		Status.CharacterOperation == AC_CHARACTER_OPERATION_RAISE_SKILL_1 &&
		Status.CharacterTerminalState == AC_CHARACTER_TERMINAL_SUCCEEDED &&
		Status.CharacterAfterValue == 101 &&
		Status.OverlayWidth == 2 && Status.OverlayHeight == 1 &&
		Status.MarkerActors == 1 && Status.bRadarPresent && Status.bRadarVisible &&
		Status.RadarClass == TEXT("/Script/AcBridge.AcRadarWidget") &&
		Status.RadarContacts == 6 && Status.RadarSourceCount == 6 &&
		FMath::IsNearlyEqual(Status.RadarRange, 75.0f) &&
		FMath::IsNearlyEqual(Status.RadarHeadingDegrees, 90.0f) &&
		Status.bRadarCoordinatesEnabled && Status.bRadarCoordinatesValid &&
		FMath::IsNearlyEqual(Status.RadarCoordinateEastWest, 56.6f) &&
		FMath::IsNearlyEqual(Status.RadarCoordinateNorthSouth, 33.3f) &&
		bActionBarReady && Status.bVitalsPresent && Status.bVitalsVisible &&
		Status.VitalsClass == TEXT("/Script/AcBridge.AcVitalsWidget") &&
		Status.bVitalsValid && Status.VitalsHealthCurrent == 95 &&
		Status.VitalsHealthMax == 110 &&
		Status.bTargetHudPresent &&
		Status.TargetHudClass == TEXT("/Script/AcBridge.AcTargetHudWidget") &&
		Status.CombatHistoryCount >= 1 && Status.bChatPresent &&
		Status.ChatClass == TEXT("/Script/AcBridge.AcChatWidget") &&
		Status.ChatHistoryCount >= 1 && Status.UiModLoaded == 0 && !Status.bUiModPresent;
	return bPass;
}

bool FAcBridgeEditorModule::EvaluateAutoMirrorLiveAssert(
	const FAcMirrorStatus& Status, double Now, bool bBaseReady)
{
	bool bPass = bBaseReady;
	const bool bLivePreWorld = Status.bConnected && !Status.bInWorld &&
		Status.bPreWorldModelPresent && Status.bPreWorldConnected &&
		Status.bPreWorldValid && !Status.bPreWorldStale &&
		Status.bPreWorldScreenPresent;
	if (bLivePreWorld)
	{
		if (Status.PreWorldMode == TEXT("character_list") &&
			!bAutoPreWorldRosterScreenshotRequested)
		{
			UAcBridgeToolset::ExecConsole(
				TEXT("ac.Screenshot ui adr0021-p1-roster-focused"));
			bAutoPreWorldRosterScreenshotRequested = true;
			AutoPreWorldRosterScreenshotDeadline = Now + 1.0;
		}
		if (bAutoPreWorldRosterScreenshotRequested &&
			Now >= AutoPreWorldRosterScreenshotDeadline &&
			!bAutoPreWorldSettingsOpened)
		{
			bAutoPreWorldSettingsOpened =
				UAcBridgeToolset::ControlSettings(
					TEXT("open"), TEXT("Interface"), TEXT("UiScale")) == TEXT("OK");
		}
		if (bAutoPreWorldSettingsOpened && Status.bSettingsPageVisible &&
			Status.SettingsCategory == TEXT("Interface") &&
			!Status.bSettingsNativeFallback &&
			!bAutoPreWorldSettingsPreviewed)
		{
			bAutoPreWorldSettingsPreviewed =
				UAcBridgeToolset::ControlSettings(
					TEXT("ui_scale"), TEXT(""), TEXT(""), AutoMirrorPreviewUiScale()) == TEXT("OK");
		}
		if (bAutoPreWorldSettingsPreviewed && Status.bSettingsPageVisible &&
			Status.bSettingsDirty && !bAutoPreWorldSettingsScreenshotRequested)
		{
			UAcBridgeToolset::ExecConsole(
				TEXT("ac.Screenshot ui adr0021-p1-roster-settings-scale-preview"));
			bAutoPreWorldSettingsScreenshotRequested = true;
			AutoPreWorldSettingsScreenshotDeadline = Now + 1.0;
		}
		if (bAutoPreWorldSettingsScreenshotRequested &&
			Now >= AutoPreWorldSettingsScreenshotDeadline &&
			!bAutoPreWorldSettingsClosed)
		{
			bAutoPreWorldSettingsClosed =
				UAcBridgeToolset::ControlSettings(
					TEXT("close"), TEXT(""), TEXT("")) == TEXT("OK");
		}
		if (bAutoPreWorldSettingsClosed &&
			Status.PreWorldMode == TEXT("character_list") &&
			Status.bPreWorldCanCreate && !bAutoPreWorldCreationSubmitted)
		{
			bAutoPreWorldCreationSubmitted =
				UAcBridgeToolset::ControlPreWorld(
					TEXT("begin_create"), TEXT("0")).StartsWith(
						TEXT("accepted=1 "));
		}
		if (bAutoPreWorldCreationSubmitted &&
			Status.PreWorldMode == TEXT("creating") &&
			!bAutoPreWorldCreationScreenshotRequested)
		{
			UAcBridgeToolset::ExecConsole(
				TEXT("ac.Screenshot ui adr0021-p1-creation-focused"));
			bAutoPreWorldCreationScreenshotRequested = true;
			AutoPreWorldCreationScreenshotDeadline = Now + 1.0;
		}
		if (bAutoPreWorldCreationScreenshotRequested &&
			Now >= AutoPreWorldCreationScreenshotDeadline &&
			!bAutoPreWorldCreationCancelled)
		{
			bAutoPreWorldCreationCancelled =
				UAcBridgeToolset::ControlPreWorld(
					TEXT("cancel_create"), TEXT("0")).StartsWith(
						TEXT("accepted=1 "));
		}
		bPass = bAutoPreWorldRosterScreenshotRequested &&
			bAutoPreWorldSettingsScreenshotRequested &&
			bAutoPreWorldSettingsClosed &&
			bAutoPreWorldCreationScreenshotRequested &&
			bAutoPreWorldCreationCancelled &&
			Status.PreWorldMode == TEXT("character_list");
	}
	else
	{
	const bool bInventoryReady = bBaseReady && Status.bInventoryValid && Status.bInventoryComplete &&
		Status.InventoryGeneration > 0 && Status.InventoryItems > 0 &&
		Status.InventoryMaximumBurden > 0;
	const bool bCharacterReady =
		Status.bCharacterValid && Status.bCharacterComplete &&
		Status.bCharacterCatalogValid && Status.CharacterLevel > 0 &&
		Status.CharacterSkills == 54 &&
		Status.CharacterAugmentations == 41;
	if (bInventoryReady && !bAutoInventoryProbeSubmitted)
	{
		bAutoInventoryProbeSubmitted = UAcBridgeToolset::SubmitInventoryTransportProbe();
	}
	bPass = bInventoryReady && bCharacterReady &&
		bAutoInventoryProbeSubmitted &&
		Status.InventoryOperationResults >= 2 &&
		Status.InventoryLastOperationRequestId != 0 &&
		Status.InventoryLastOperationState == AC_INVENTORY_OPERATION_FAILED &&
		Status.InventoryLastOperationError == AC_INVENTORY_ERROR_NOT_IMPLEMENTED;
	}
	return bPass;
}

void FAcBridgeEditorModule::LogAutoMirrorAssertPass(
	const FAcMirrorStatus& Status, double Now,
	UMattekarMapSubsystem* MapSubsystem, UAcMapModel* MapModel)
{
	if (AutoMirrorAssertMode.Equals(TEXT("live"), ESearchCase::IgnoreCase) &&
		!Status.bInWorld)
	{
		UE_LOG(LogAcBridgeHarness, Display,
			TEXT("AC_HARNESS_PREWORLD_P1 roster_capture=%d settings_capture=%d settings_closed=%d creation_capture=%d creation_cancelled=%d returned_to_roster=%d"),
			bAutoPreWorldRosterScreenshotRequested ? 1 : 0,
			bAutoPreWorldSettingsScreenshotRequested ? 1 : 0,
			bAutoPreWorldSettingsClosed ? 1 : 0,
			bAutoPreWorldCreationScreenshotRequested ? 1 : 0,
			bAutoPreWorldCreationCancelled ? 1 : 0,
			Status.PreWorldMode == TEXT("character_list") ? 1 : 0);
	}
	UE_LOG(LogAcBridgeHarness, Display,
		TEXT("AC_HARNESS_SETTINGS resolved_observed=%d present=%d page=%d class=%s category=%s dirty=%d native_fallback=%d screenshot=%d closed=%d"),
		bAutoSettingsResolvedObserved ? 1 : 0,
		Status.bSettingsMenuPresent ? 1 : 0,
		Status.bSettingsPageVisible ? 1 : 0,
		*Status.SettingsWidgetClass,
		*Status.SettingsCategory,
		Status.bSettingsDirty ? 1 : 0,
		Status.bSettingsNativeFallback ? 1 : 0,
		bAutoSettingsScreenshotRequested ? 1 : 0,
		bAutoSettingsClosed ? 1 : 0);
	UE_LOG(LogAcBridgeHarness, Display,
		TEXT("AC_HARNESS_PREWORLD model=%d connected=%d valid=%d stale=%d ")
		TEXT("mode=%s generation=%lld screen=%d roster=%d/%d/%d ")
		TEXT("selected=%s create=%d delete=%d"),
		Status.bPreWorldModelPresent ? 1 : 0,
		Status.bPreWorldConnected ? 1 : 0,
		Status.bPreWorldValid ? 1 : 0,
		Status.bPreWorldStale ? 1 : 0,
		*Status.PreWorldMode,
		Status.PreWorldGeneration,
		Status.bPreWorldScreenPresent ? 1 : 0,
		Status.PreWorldRosterCount,
		Status.PreWorldActiveCount,
		Status.PreWorldDeletedCount,
		*Status.PreWorldSelectedGid,
		Status.bPreWorldCanCreate ? 1 : 0,
		Status.bPreWorldCanDelete ? 1 : 0);
	UE_LOG(LogAcBridgeHarness, Display,
		TEXT("AC_HARNESS_ACTION_BAR present=%d visible=%d class=%s presentation=%d tab=%d/%d spells=%d selected=%s first_icon=%s cooldown=%.1f"),
		Status.bActionBarPresent ? 1 : 0, Status.bActionBarVisible ? 1 : 0,
		*Status.ActionBarClass, Status.ActionBarPresentation, Status.ActionBarActiveTab,
		Status.ActionBarTabCount, Status.ActionBarActiveSpellCount,
		*Status.ActionBarSelectedSpellId, *Status.ActionBarFirstIconId,
		Status.ActionBarSecondCooldownRemaining);
	UE_LOG(LogAcBridgeHarness, Display,
		TEXT("AC_HARNESS_CHARACTER valid=%d complete=%d catalog=%d level=%d available_xp=%lld credits=%d skills=%d augmentations=%d focus=%d result=%d/%d/%d/%d"),
		Status.bCharacterValid ? 1 : 0, Status.bCharacterComplete ? 1 : 0,
		Status.bCharacterCatalogValid ? 1 : 0, Status.CharacterLevel,
		Status.CharacterAvailableXp, Status.CharacterAvailableSkillCredits,
		Status.CharacterSkills, Status.CharacterAugmentations,
		Status.CharacterFocusEffective,
		Status.bCharacterOperationResult ? 1 : 0,
		Status.CharacterOperation, Status.CharacterTerminalState,
		Status.CharacterAfterValue);
	UE_LOG(LogAcBridgeHarness, Display,
		TEXT("AC_HARNESS_CHARACTER_SHEET present=%d visible=%d class=%s tab=%d rows=%d selected=%d search=\"%s\" default_hidden=%d"),
		Status.bCharacterSheetPresent ? 1 : 0,
		Status.bCharacterSheetVisible ? 1 : 0,
		*Status.CharacterSheetClass,
		Status.CharacterSheetTab,
		Status.CharacterSheetVisibleRows,
		Status.CharacterSheetSelectedRow,
		*Status.CharacterSheetSearch,
		bAutoCharacterSheetDefaultObserved ? 1 : 0);
	UE_LOG(LogAcBridgeHarness, Display,
		TEXT("AC_HARNESS_ASSERT PASS mode=%s preworld=%d/%d/%d/%s/%lld/%d/%d/%d/%d frame=%lld published=%d mirrored=%d terrain=%d envcells=%d overlay=%dx%d markers=%d radar=%d/%d radar_class=%s radar_contacts=%d/%d radar_range=%.1f radar_heading=%.1f radar_coordinates=%d/%d radar_ew=%.1f radar_ns=%.1f vitals=%d/%d vitals_class=%s health=%d/%d inventory=%d/%d inventory_flags=%lld inventory_generation=%lld inventory_items=%d burden=%d/%d inventory_op=%d/%lld/%d/%d inventory_applies=%lld inventory_rebuilds=%lld inventory_idle=%d inventory_details=%d/%d/%d/0x%05X/%d/%lld inventory_comparison=%d/%d/%d target_hud=%d target_hud_class=%s combat_window=%d combat_history=%d chat=%d chat_class=%s chat_history=%d action_bar=%d/%d action_class=%s action_mode=%d action_tab=%d/%d action_spells=%d action_selected=%s action_icon=%s action_cooldown=%.1f character=%d/%d/%d character_model=%d character_level=%d character_skills=%d character_augmentations=%d character_sheet=%d/%d character_tab=%d character_rows=%d character_selected=%d character_applies=%lld character_rebuilds=%lld character_frame=%.0fx%.0f character_idle=1 map=%d/%d/%d/%d/%d/%.2f/%.2f marker_probe=%d ui_mods=%d/%d ui_mod_class=%s ui_mod_text=\"%s\""),
		*AutoMirrorAssertMode,
		Status.bPreWorldModelPresent ? 1 : 0,
		Status.bPreWorldConnected ? 1 : 0,
		Status.bPreWorldValid ? 1 : 0,
		*Status.PreWorldMode,
		Status.PreWorldGeneration,
		Status.bPreWorldScreenPresent ? 1 : 0,
		Status.PreWorldRosterCount,
		Status.PreWorldActiveCount,
		Status.PreWorldDeletedCount,
		Status.FrameIndex, Status.PublishedObjects,
		Status.MirroredActors, Status.TerrainActors, Status.EnvCellActors,
		Status.OverlayWidth, Status.OverlayHeight, Status.MarkerActors,
		Status.bRadarPresent ? 1 : 0, Status.bRadarVisible ? 1 : 0, *Status.RadarClass,
		Status.RadarContacts, Status.RadarSourceCount, Status.RadarRange,
		Status.RadarHeadingDegrees,
		Status.bRadarCoordinatesEnabled ? 1 : 0,
		Status.bRadarCoordinatesValid ? 1 : 0,
		Status.RadarCoordinateEastWest, Status.RadarCoordinateNorthSouth,
		Status.bVitalsPresent ? 1 : 0, Status.bVitalsVisible ? 1 : 0,
		*Status.VitalsClass, Status.VitalsHealthCurrent, Status.VitalsHealthMax,
		Status.bInventoryValid ? 1 : 0, Status.bInventoryComplete ? 1 : 0,
		Status.InventoryFlags, Status.InventoryGeneration, Status.InventoryItems,
		Status.InventoryCurrentBurden, Status.InventoryMaximumBurden,
		Status.InventoryOperationResults, Status.InventoryLastOperationRequestId,
		Status.InventoryLastOperationState, Status.InventoryLastOperationError,
		Status.InventoryContentApplies, Status.InventoryContentRebuilds,
		bAutoInventoryIdleBaselineCaptured &&
			Now >= AutoInventoryIdleDeadline &&
			Status.InventoryContentApplies >
				AutoInventoryIdleContentApplies &&
			Status.InventoryContentRebuilds ==
				AutoInventoryIdleContentRebuilds ? 1 : 0,
		Status.InventoryDetailsCached, Status.InventoryDetailsKnown,
		Status.InventoryDetailSpells, Status.InventoryDetailValueBits,
		Status.InventoryDetailTextChars, Status.InventoryDetailOverflow,
		Status.InventoryComparisonOccupants, Status.InventoryComparisonComparable,
		Status.InventoryComparisonWeaponDamageDelta,
		Status.bTargetHudPresent ? 1 : 0, *Status.TargetHudClass,
		Status.bCombatWindowPresent ? 1 : 0, Status.CombatHistoryCount,
		Status.bChatPresent ? 1 : 0, *Status.ChatClass,
		Status.ChatHistoryCount, Status.bActionBarPresent ? 1 : 0,
		Status.bActionBarVisible ? 1 : 0, *Status.ActionBarClass,
		Status.ActionBarPresentation, Status.ActionBarActiveTab,
		Status.ActionBarTabCount, Status.ActionBarActiveSpellCount,
		*Status.ActionBarSelectedSpellId, *Status.ActionBarFirstIconId,
		Status.ActionBarSecondCooldownRemaining,
		Status.bCharacterValid ? 1 : 0,
		Status.bCharacterComplete ? 1 : 0,
		Status.bCharacterCatalogValid ? 1 : 0,
		Status.CharacterModelVersion,
		Status.CharacterLevel,
		Status.CharacterSkills,
		Status.CharacterAugmentations,
		Status.bCharacterSheetPresent ? 1 : 0,
		Status.bCharacterSheetVisible ? 1 : 0,
		Status.CharacterSheetTab,
		Status.CharacterSheetVisibleRows,
		Status.CharacterSheetSelectedRow,
		Status.CharacterSnapshotApplies,
		Status.CharacterSheetContentRebuilds,
		Status.CharacterSheetWidth,
		Status.CharacterSheetHeight,
		MapSubsystem != nullptr && MapSubsystem->IsSessionInWorld() ? 1 : 0,
		MapSubsystem != nullptr && MapSubsystem->IsMapOpen() ? 1 : 0,
		MapModel != nullptr && MapModel->HasPlayerPosition() ? 1 : 0,
		MapModel != nullptr && MapModel->IsPlayerCoordinateQueryValid() ? 1 : 0,
		bAutoMapPointerProbePassed ? 1 : 0,
		MapModel != nullptr ? MapModel->GetPlayerCoordinateEastWest() : 0.0,
		MapModel != nullptr ? MapModel->GetPlayerCoordinateNorthSouth() : 0.0,
		bAutoMapMarkerProbePassed ? 1 : 0,
		Status.UiModLoaded, Status.UiModConfigured,
		Status.UiModClasses.Num() > 0 ? *Status.UiModClasses[0] : TEXT(""),
		*Status.UiModText.Replace(TEXT("\n"), TEXT(" | ")));
}

void FAcBridgeEditorModule::LogAutoMirrorAssertFail(
	const FAcMirrorStatus& Status, double Now,
	UMattekarMapSubsystem* MapSubsystem, UAcMapModel* MapModel,
	const FAcMapPlayerState& RawMapState, uint32 RawBridgeEpoch, bool bRawMapRead)
{
	UE_LOG(LogAcBridgeHarness, Error,
		TEXT("AC_HARNESS_MAP session=%d open=%d raw=%d flags=%d/%d/%d "
			"epoch=%u/%u player=0x%08X expected=%s frame=%llu/%lld coords=%.2f/%.2f"),
		MapSubsystem != nullptr && MapSubsystem->IsSessionInWorld() ? 1 : 0,
		MapSubsystem != nullptr && MapSubsystem->IsMapOpen() ? 1 : 0,
		bRawMapRead ? 1 : 0, RawMapState.bSnapshotValid ? 1 : 0,
		RawMapState.bMarkerValid ? 1 : 0,
		RawMapState.bCoordinateQueryValid ? 1 : 0,
		RawMapState.BridgeEpoch, RawBridgeEpoch, RawMapState.PlayerIid,
		*Status.PlayerObjectId, RawMapState.ObservedFrame, Status.FrameIndex,
		RawMapState.CoordinateEastWest, RawMapState.CoordinateNorthSouth);
	UE_LOG(LogAcBridgeHarness, Error,
		TEXT("AC_HARNESS_ACTION_BAR present=%d visible=%d class=%s presentation=%d tab=%d/%d spells=%d selected=%s first_icon=%s cooldown=%.1f"),
		Status.bActionBarPresent ? 1 : 0, Status.bActionBarVisible ? 1 : 0,
		*Status.ActionBarClass, Status.ActionBarPresentation, Status.ActionBarActiveTab,
		Status.ActionBarTabCount, Status.ActionBarActiveSpellCount,
		*Status.ActionBarSelectedSpellId, *Status.ActionBarFirstIconId,
		Status.ActionBarSecondCooldownRemaining);
	UE_LOG(LogAcBridgeHarness, Error,
		TEXT("AC_HARNESS_CHARACTER valid=%d complete=%d catalog=%d level=%d available_xp=%lld credits=%d skills=%d augmentations=%d focus=%d result=%d/%d/%d/%d"),
		Status.bCharacterValid ? 1 : 0, Status.bCharacterComplete ? 1 : 0,
		Status.bCharacterCatalogValid ? 1 : 0, Status.CharacterLevel,
		Status.CharacterAvailableXp, Status.CharacterAvailableSkillCredits,
		Status.CharacterSkills, Status.CharacterAugmentations,
		Status.CharacterFocusEffective,
		Status.bCharacterOperationResult ? 1 : 0,
		Status.CharacterOperation, Status.CharacterTerminalState,
		Status.CharacterAfterValue);
	UE_LOG(LogAcBridgeHarness, Error,
		TEXT("AC_HARNESS_CHARACTER_SHEET present=%d visible=%d class=%s tab=%d rows=%d selected=%d search=\"%s\" default_hidden=%d"),
		Status.bCharacterSheetPresent ? 1 : 0,
		Status.bCharacterSheetVisible ? 1 : 0,
		*Status.CharacterSheetClass,
		Status.CharacterSheetTab,
		Status.CharacterSheetVisibleRows,
		Status.CharacterSheetSelectedRow,
		*Status.CharacterSheetSearch,
		bAutoCharacterSheetDefaultObserved ? 1 : 0);
	UE_LOG(LogAcBridgeHarness, Error,
		TEXT("AC_HARNESS_ASSERT FAIL mode=%s preworld=%d/%d/%d/%s/%lld/%d/%d/%d/%d connected=%d in_world=%d published=%d mirrored=%d overlay=%dx%d markers=%d radar=%d/%d radar_class=%s radar_contacts=%d/%d radar_range=%.1f radar_heading=%.1f radar_coordinates=%d/%d radar_ew=%.1f radar_ns=%.1f vitals=%d/%d vitals_class=%s health=%d/%d inventory=%d/%d inventory_flags=%lld inventory_generation=%lld inventory_items=%d burden=%d/%d inventory_op=%d/%lld/%d/%d inventory_applies=%lld inventory_rebuilds=%lld inventory_idle=%d inventory_details=%d/%d/%d/0x%05X/%d/%lld inventory_comparison=%d/%d/%d target_hud=%d target_hud_class=%s combat_window=%d combat_history=%d chat=%d chat_class=%s chat_history=%d action_bar=%d/%d action_class=%s action_mode=%d action_tab=%d/%d action_spells=%d action_selected=%s action_icon=%s action_cooldown=%.1f character=%d/%d/%d character_model=%d character_level=%d character_skills=%d character_augmentations=%d character_sheet=%d/%d character_tab=%d character_rows=%d character_selected=%d character_applies=%lld character_rebuilds=%lld character_frame=%.0fx%.0f character_idle=%d map=%d/%d/%d/%d/%d/%.2f/%.2f marker_probe=%d ui_mods=%d/%d ui_mod_class=%s ui_mod_text=\"%s\""),
		*AutoMirrorAssertMode,
		Status.bPreWorldModelPresent ? 1 : 0,
		Status.bPreWorldConnected ? 1 : 0,
		Status.bPreWorldValid ? 1 : 0,
		*Status.PreWorldMode,
		Status.PreWorldGeneration,
		Status.bPreWorldScreenPresent ? 1 : 0,
		Status.PreWorldRosterCount,
		Status.PreWorldActiveCount,
		Status.PreWorldDeletedCount,
		Status.bConnected ? 1 : 0, Status.bInWorld ? 1 : 0,
		Status.PublishedObjects, Status.MirroredActors,
		Status.OverlayWidth, Status.OverlayHeight, Status.MarkerActors,
		Status.bRadarPresent ? 1 : 0, Status.bRadarVisible ? 1 : 0, *Status.RadarClass,
		Status.RadarContacts, Status.RadarSourceCount, Status.RadarRange,
		Status.RadarHeadingDegrees,
		Status.bRadarCoordinatesEnabled ? 1 : 0,
		Status.bRadarCoordinatesValid ? 1 : 0,
		Status.RadarCoordinateEastWest, Status.RadarCoordinateNorthSouth,
		Status.bVitalsPresent ? 1 : 0, Status.bVitalsVisible ? 1 : 0,
		*Status.VitalsClass, Status.VitalsHealthCurrent, Status.VitalsHealthMax,
		Status.bInventoryValid ? 1 : 0, Status.bInventoryComplete ? 1 : 0,
		Status.InventoryFlags, Status.InventoryGeneration, Status.InventoryItems,
		Status.InventoryCurrentBurden, Status.InventoryMaximumBurden,
		Status.InventoryOperationResults, Status.InventoryLastOperationRequestId,
		Status.InventoryLastOperationState, Status.InventoryLastOperationError,
		Status.InventoryContentApplies, Status.InventoryContentRebuilds,
		bAutoInventoryIdleBaselineCaptured &&
			Now >= AutoInventoryIdleDeadline &&
			Status.InventoryContentApplies >
				AutoInventoryIdleContentApplies &&
			Status.InventoryContentRebuilds ==
				AutoInventoryIdleContentRebuilds ? 1 : 0,
		Status.InventoryDetailsCached, Status.InventoryDetailsKnown,
		Status.InventoryDetailSpells, Status.InventoryDetailValueBits,
		Status.InventoryDetailTextChars, Status.InventoryDetailOverflow,
		Status.InventoryComparisonOccupants, Status.InventoryComparisonComparable,
		Status.InventoryComparisonWeaponDamageDelta,
		Status.bTargetHudPresent ? 1 : 0, *Status.TargetHudClass,
		Status.bCombatWindowPresent ? 1 : 0, Status.CombatHistoryCount,
		Status.bChatPresent ? 1 : 0, *Status.ChatClass,
		Status.ChatHistoryCount, Status.bActionBarPresent ? 1 : 0,
		Status.bActionBarVisible ? 1 : 0, *Status.ActionBarClass,
		Status.ActionBarPresentation, Status.ActionBarActiveTab,
		Status.ActionBarTabCount, Status.ActionBarActiveSpellCount,
		*Status.ActionBarSelectedSpellId, *Status.ActionBarFirstIconId,
		Status.ActionBarSecondCooldownRemaining,
		Status.bCharacterValid ? 1 : 0,
		Status.bCharacterComplete ? 1 : 0,
		Status.bCharacterCatalogValid ? 1 : 0,
		Status.CharacterModelVersion,
		Status.CharacterLevel,
		Status.CharacterSkills,
		Status.CharacterAugmentations,
		Status.bCharacterSheetPresent ? 1 : 0,
		Status.bCharacterSheetVisible ? 1 : 0,
		Status.CharacterSheetTab,
		Status.CharacterSheetVisibleRows,
		Status.CharacterSheetSelectedRow,
		Status.CharacterSnapshotApplies,
		Status.CharacterSheetContentRebuilds,
		Status.CharacterSheetWidth,
		Status.CharacterSheetHeight,
		bAutoCharacterIdleBaselineCaptured &&
			Now >= AutoCharacterIdleDeadline &&
			Status.CharacterSnapshotApplies ==
				AutoCharacterIdleSnapshotApplies &&
			Status.CharacterSheetContentRebuilds ==
				AutoCharacterIdleContentRebuilds ? 1 : 0,
		MapSubsystem != nullptr && MapSubsystem->IsSessionInWorld() ? 1 : 0,
		MapSubsystem != nullptr && MapSubsystem->IsMapOpen() ? 1 : 0,
		MapModel != nullptr && MapModel->HasPlayerPosition() ? 1 : 0,
		MapModel != nullptr && MapModel->IsPlayerCoordinateQueryValid() ? 1 : 0,
		bAutoMapPointerProbePassed ? 1 : 0,
		MapModel != nullptr ? MapModel->GetPlayerCoordinateEastWest() : 0.0,
		MapModel != nullptr ? MapModel->GetPlayerCoordinateNorthSouth() : 0.0,
		bAutoMapMarkerProbePassed ? 1 : 0,
		Status.UiModLoaded, Status.UiModConfigured,
		Status.UiModClasses.Num() > 0 ? *Status.UiModClasses[0] : TEXT(""),
		*Status.UiModText.Replace(TEXT("\n"), TEXT(" | ")));
}

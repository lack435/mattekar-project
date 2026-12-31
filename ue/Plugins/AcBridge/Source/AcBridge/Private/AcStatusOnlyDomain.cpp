#include "AcStatusOnlyDomain.h"

#include "AcAppFocus.h"
#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCharacterSheetTypes.h"
#include "AcChatColors.h"
#include "AcChatDomain.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLinkStatusDomain.h"
#include "AcLinkStatusModel.h"
#include "AcLobbyDomain.h"
#include "AcMapRetailLayout.h"
#include "AcStatusOnlyComponents.h"
#include "AcStatusOnlyPanel.h"
#include "AcUiInventoryModel.h"
#include "AcStatusOnlyWindow.h"
#include "AcTeleportGate.h"
#include "AcTextStyle.h"
#include "AcUiModel.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiZBands.h"
#include "AcVideoMemory.h"
#include "AcWorldHibernateRenderer.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "RHIGlobals.h"

static TAutoConsoleVariable<float> CVarStatusOnlyDebounceSeconds(
	TEXT("ac.StatusOnly.DebounceSeconds"),
	4.0f,
	TEXT("Seconds an unfocused window must stay out of focus before Status-only mode hibernates 3D presentation."));

static TAutoConsoleVariable<float> CVarStatusOnlyMaxFps(
	TEXT("ac.StatusOnly.MaxFPS"),
	5.0f,
	TEXT("Frame rate cap (1..30 FPS) once world presentation is hibernated in Status-only mode."));

static void RunStatusOnlyToggleCommand(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcStatusOnlyDomain* Domain = Bridge ? Bridge->GetDomain<UAcStatusOnlyDomain>() : nullptr;
	if (!Domain)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_STATUS_ONLY refused: no status-only domain in this world"));
		return;
	}
	Domain->ToggleManualHibernate();
	Output.Logf(TEXT("AC_STATUS_ONLY manual=%d override=%d state=%d"),
		Domain->IsManualHibernateActive() ? 1 : 0,
		static_cast<int32>(Domain->GetManualOverride()),
		static_cast<int32>(Domain->GetState()));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GStatusOnlyToggleCommand(
	TEXT("ac.StatusOnly.Toggle"),
	TEXT("Manually toggle Status-only world hibernation for the current Native session (#8437)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunStatusOnlyToggleCommand));

bool FAcStatusOnlyStateMachine::CanHibernate(const FAcStatusOnlyInput& Input)
{
	return Input.bInWorld && Input.bNativeBackend && Input.bRemasteredView && !Input.bWorldExitVisual;
}

bool FAcStatusOnlyStateMachine::Step(const FAcStatusOnlyInput& Input)
{
	if (!CanHibernate(Input))
	{
		Reset();
		return false;
	}
	if (Input.ManualOverride == EAcStatusOnlyManualOverride::ForceHibernate)
	{
		UnfocusedElapsedSeconds = 0.0f;
		State = EAcStatusOnlyState::Hibernated;
		return true;
	}
	if (Input.ManualOverride == EAcStatusOnlyManualOverride::ForceResume)
	{
		Reset();
		return false;
	}
	if (State == EAcStatusOnlyState::Hibernated)
	{
		return true;
	}
	if (Input.UnfocusedMode != EAcUnfocusedMode::StatusOnly || Input.bHasFocus)
	{
		Reset();
		return false;
	}

	const float ClampedDt = FMath::Clamp(Input.DeltaSeconds, 0.0f, MaxStepDeltaSeconds);
	UnfocusedElapsedSeconds += ClampedDt;
	const float Threshold = FMath::Max(0.0f, Input.DebounceSeconds);
	if (UnfocusedElapsedSeconds >= Threshold)
	{
		State = EAcStatusOnlyState::Hibernated;
		return true;
	}
	State = EAcStatusOnlyState::Debouncing;
	return false;
}

void FAcStatusOnlyStateMachine::Reset()
{
	State = EAcStatusOnlyState::Active;
	UnfocusedElapsedSeconds = 0.0f;
}

float UAcStatusOnlyDomain::GetDebounceSeconds()
{
	return FMath::Max(0.0f, CVarStatusOnlyDebounceSeconds.GetValueOnGameThread());
}

float UAcStatusOnlyDomain::GetMaxFps()
{
	return FMath::Clamp(CVarStatusOnlyMaxFps.GetValueOnGameThread(), 1.0f, 30.0f);
}

void UAcStatusOnlyDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Lobby = Owner.GetDomain<UAcLobbyDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	CharacterDomain = Owner.GetDomain<UAcCharacterDomain>();
	LinkStatusDomain = Owner.GetDomain<UAcLinkStatusDomain>();
	ChatDomain = Owner.GetDomain<UAcChatDomain>();
	UiModel = Owner.GetUiModel();
	StateMachine.Reset();
	ManualOverride = EAcStatusOnlyManualOverride::None;
	bOwnedHibernation = false;
}

void UAcStatusOnlyDomain::Deinitialize()
{
	OnBridgeLost();
	Subsystem = nullptr;
	Lobby = nullptr;
	LegacyView = nullptr;
	TeleportGate = nullptr;
	CharacterDomain = nullptr;
	LinkStatusDomain = nullptr;
	ChatDomain = nullptr;
	UiModel = nullptr;
}

void UAcStatusOnlyDomain::OnBridgeLost()
{
	RestoreStatusWindow();
	RemoveStatusPanel();
	ManualOverride = EAcStatusOnlyManualOverride::None;
	StateMachine.Reset();
	if (bOwnedHibernation && Subsystem)
	{
		bOwnedHibernation = false;
		Subsystem->SetWorldPresentationHibernated(false);
	}
	bOwnedHibernation = false;
}

void UAcStatusOnlyDomain::ToggleManualHibernate()
{
	const bool bDirectHibernate = !bOwnedHibernation && Subsystem && Subsystem->IsWorldPresentationHibernated();
	const bool bCurrentlyHibernated = bDirectHibernate
		|| ManualOverride == EAcStatusOnlyManualOverride::ForceHibernate
		|| (ManualOverride != EAcStatusOnlyManualOverride::ForceResume
			&& (StateMachine.GetState() == EAcStatusOnlyState::Hibernated || bOwnedHibernation));
	if (bCurrentlyHibernated)
	{
		RestorePresentation();
		return;
	}
	ManualOverride = EAcStatusOnlyManualOverride::ForceHibernate;
	UE_LOG(LogAcBridge, Log, TEXT("[status-only] manual override -> hibernate"));
}

void UAcStatusOnlyDomain::RestorePresentation()
{
	ManualOverride = EAcStatusOnlyManualOverride::ForceResume;
	if (!bOwnedHibernation && Subsystem && Subsystem->IsWorldPresentationHibernated())
	{
		// Direct ac.StatusOnly.Hibernate 1 is not domain-owned, so resume presentation immediately.
		Subsystem->SetWorldPresentationHibernated(false);
	}
	UE_LOG(LogAcBridge, Log, TEXT("[status-only] manual override -> resume"));
}

void UAcStatusOnlyDomain::RestoreStatusWindow()
{
	if (StatusWindow)
	{
		StatusWindow->Restore();
		StatusWindow.Reset();
	}
}

void UAcStatusOnlyDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Subsystem || GUsingNullRHI || IsRunningCommandlet())
	{
		return;
	}

	const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const bool bHasFocus = AcAppFocus::HasInputFocus();
	const EAcUnfocusedMode UnfocusedMode = PlayerSettings ? PlayerSettings->GetUnfocusedMode() : EAcUnfocusedMode::Full;

	// If an external console command explicitly resumed presentation, release our ownership
	// and suppress automatic re-hibernation until focus returns.
	if (bOwnedHibernation && !Subsystem->IsWorldPresentationHibernated())
	{
		RestoreStatusWindow();
		bOwnedHibernation = false;
		StateMachine.Reset();
		ManualOverride = EAcStatusOnlyManualOverride::ForceResume;
	}

	if (UAcBridgeInput* InputSource = Subsystem->GetInputSource();
		Ctx.bInWorld && InputSource && InputSource->ConsumeActionPressed(TEXT("ui.enter_status_only")))
	{
		ToggleManualHibernate();
	}

	FAcStatusOnlyInput Input;
	Input.bInWorld = Ctx.bInWorld;
	Input.bNativeBackend = Lobby && Lobby->IsNativeBackend();
	Input.bRemasteredView = !LegacyView || LegacyView->GetHudPresentationMode() == EAcLegacyViewMode::Remastered;
	Input.bWorldExitVisual = TeleportGate && TeleportGate->IsHoldingWorldExitPortalVisual();
	Input.bHasFocus = bHasFocus;
	Input.UnfocusedMode = UnfocusedMode;
	Input.ManualOverride = ManualOverride;
	Input.DebounceSeconds = GetDebounceSeconds();
	Input.DeltaSeconds = Dt;

	if (!FAcStatusOnlyStateMachine::CanHibernate(Input))
	{
		ManualOverride = EAcStatusOnlyManualOverride::None;
		Input.ManualOverride = EAcStatusOnlyManualOverride::None;
	}

	const bool bWantHibernated = StateMachine.Step(Input);
	if (ManualOverride == EAcStatusOnlyManualOverride::ForceResume
		&& (bHasFocus || UnfocusedMode != EAcUnfocusedMode::StatusOnly))
	{
		ManualOverride = EAcStatusOnlyManualOverride::None;
	}
	UGameViewportClient* Viewport = Ctx.World ? Ctx.World->GetGameViewport() : nullptr;
	if (bWantHibernated && Viewport && !StatusWindow)
	{
		StatusWindow = FAcStatusOnlyWindow::Park(*Viewport);
	}
	if (bWantHibernated && !bOwnedHibernation)
	{
		bOwnedHibernation = true;
		Subsystem->SetWorldPresentationHibernated(true);
	}
	else if (!bWantHibernated && bOwnedHibernation)
	{
		RestoreStatusWindow();
		bOwnedHibernation = false;
		Subsystem->SetWorldPresentationHibernated(false);
	}

	if (Subsystem->IsWorldPresentationHibernated() && Ctx.bInWorld)
	{
		if (Viewport)
		{
			if (StatusWindow)
			{
				StatusWindow->RememberTile();
			}
			EnsureStatusPanel(*Viewport);
			if (StatusPanel)
			{
				StatusPanel->UpdateSnapshot(BuildPanelSnapshot(Ctx));
			}
		}
		else
		{
			RestoreStatusWindow();
			RemoveStatusPanel();
		}
	}
	else
	{
		RemoveStatusPanel();
	}
}

void UAcStatusOnlyDomain::EnsureStatusPanel(UGameViewportClient& Viewport)
{
	if (StatusPanel && PanelViewport.Get() == &Viewport && bCompactPanel == StatusWindow.IsValid())
	{
		return;
	}
	RemoveStatusPanel();
	bCompactPanel = StatusWindow.IsValid();
	StatusPanel = SNew(SAcStatusOnlyPanel)
		.Compact(bCompactPanel)
		.OnRestore(FSimpleDelegate::CreateUObject(this, &UAcStatusOnlyDomain::RestorePresentation));
	Viewport.AddViewportWidgetContent(StatusPanel.ToSharedRef(), AcUiZBands::StatusOnlyPanel);
	PanelViewport = &Viewport;
}

void UAcStatusOnlyDomain::RemoveStatusPanel()
{
	if (StatusPanel)
	{
		if (UGameViewportClient* Viewport = PanelViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(StatusPanel.ToSharedRef());
		}
	}
	StatusPanel.Reset();
	PanelViewport.Reset();
}

FAcStatusOnlyPanelSnapshot UAcStatusOnlyDomain::BuildPanelSnapshot(const FAcFrameContextV2& Ctx)
{
	FAcStatusOnlyPanelSnapshot Snapshot;
	if (CharacterDomain)
	{
		Snapshot.CharacterName = CharacterDomain->GetSheetIdentity().Name;
	}

	if (UiModel)
	{
		const FAcUiVitals& Vitals = UiModel->GetVitals();
		Snapshot.bVitalsValid = Vitals.bValid;
		Snapshot.HealthCurrent = Vitals.HealthCurrent;
		Snapshot.HealthMax = Vitals.HealthMax;
		Snapshot.StaminaCurrent = Vitals.StaminaCurrent;
		Snapshot.StaminaMax = Vitals.StaminaMax;
		Snapshot.ManaCurrent = Vitals.ManaCurrent;
		Snapshot.ManaMax = Vitals.ManaMax;

		const FAcUiSelection& Selection = UiModel->GetSelection();
		Snapshot.bHasTarget = Selection.bValid && Selection.bHasTarget;
		if (Snapshot.bHasTarget)
		{
			Snapshot.TargetName = Selection.Name;
			Snapshot.bTargetHealthValid = Selection.bHealthValid;
			Snapshot.TargetHealthFraction = Selection.HealthFraction;
		}
	}

	if (const UAcBridgeInput* InputSource = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Snapshot.CombatMode = InputSource->GetCombatMode();
	}

	FAcTeleportState Teleport{};
	if (Ctx.Reader && Ctx.Reader->ReadTeleport(Teleport) && Teleport.bActive)
	{
		Snapshot.bInPortalSpace = true;
	}
	else if (const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Ctx.PresentationProvider.GetPresentationFrame())
	{
		if (Frame->bHavePlayerLandblock && Frame->PlayerCellId != 0u)
		{
			Snapshot.bHasCoordinates = AcMapRetail::FindPositionCoordinates(
				Frame->PlayerCellId, Frame->PlayerAcLocalOrigin.X, Frame->PlayerAcLocalOrigin.Y,
				Snapshot.EastWest, Snapshot.NorthSouth);
		}
	}

	if (const UAcLinkStatusModel* LinkModel = LinkStatusDomain ? LinkStatusDomain->GetModel() : nullptr)
	{
		Snapshot.bLinkValid = LinkModel->IsValid();
		Snapshot.bLinkConnected = LinkModel->IsConnected();
		Snapshot.bLatencyValid = LinkModel->HasLatency();
		Snapshot.LatencyMs = LinkModel->GetLatencyMs();
	}

	const FAcVideoMemoryReading Vram = AcVideoMemory::Read();
	if (Vram.IsValid())
	{
		constexpr double BytesPerMb = 1024.0 * 1024.0;
		Snapshot.bVramValid = true;
		Snapshot.VramUsedMb = static_cast<float>(static_cast<double>(Vram.UsageBytes) / BytesPerMb);
		Snapshot.VramBudgetMb = static_cast<float>(static_cast<double>(Vram.BudgetBytes) / BytesPerMb);
	}

	// #8884: burden, from the Inventory model the Character sheet's Information tab and the Inventory meter read.
	if (const UAcUiInventoryModel* Inventory = Subsystem ? Subsystem->GetInventoryModel() : nullptr;
		Inventory && Inventory->IsValid() && Inventory->GetMaximumBurden() > 0)
	{
		Snapshot.bBurdenValid = true;
		Snapshot.BurdenCurrent = Inventory->GetCurrentBurden();
		Snapshot.BurdenCapacity = Inventory->GetMaximumBurden();
	}

	// #8700: the spell component counts, while the inventory snapshot is whole (a partial one would undercount).
	if (const UAcUiInventoryModel* Inventory = Subsystem ? Subsystem->GetInventoryModel() : nullptr;
		Inventory && Inventory->IsValid() && Inventory->IsComplete())
	{
		if (SeenComponentsPlayerIid != Inventory->GetPlayerIid())
		{
			SeenComponentsPlayerIid = Inventory->GetPlayerIid();
			SeenComponentGroups.Reset();
		}
		Snapshot.Components = AcStatusOnlyComponents::Collect(
			[Inventory](int64 Wcid) { return Inventory->CountHeld(Wcid); },
			AcStatusOnlyComponents::GetWarnBelow(), SeenComponentGroups);
	}

	Snapshot.bRendererHibernated = Subsystem
		&& Subsystem->GetWorldHibernateRendererPhase() == EAcWorldHibernateRendererPhase::Hibernated;
	if (ChatDomain)
	{
		const TArray<FAcChatLogLine>& Lines = ChatDomain->GetChatLog().GetLines();
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		TArray<FAcStatusOnlyChatEntry> ReverseEntries;
		ReverseEntries.Reserve(FAcStatusOnlyPanelSnapshot::MaxRecentChatLines);
		for (int32 LineIndex = Lines.Num() - 1;
			LineIndex >= 0 && ReverseEntries.Num() < FAcStatusOnlyPanelSnapshot::MaxRecentChatLines;
			--LineIndex)
		{
			const FAcChatLogLine& ChatLine = Lines[LineIndex];
			const FString Trimmed = ChatLine.Line.TrimStartAndEnd();
			if (Trimmed.IsEmpty())
			{
				continue;
			}
			const EAcChatKind ColorKind = ChatLine.ColorKind.Get(ChatLine.Kind);
			const FName Token = ChatLine.ColorToken.IsSet()
				? *ChatLine.ColorToken
				: AcChatColors::TokenFor(ColorKind, ChatLine.ChatType);
			const FLinearColor* ResolvedColor = Theme.Find(Token, bHighContrast);
			FAcStatusOnlyChatEntry Entry;
			Entry.Text = Trimmed;
			Entry.Color = ResolvedColor ? *ResolvedColor : AcTextStyle::Text();
			ReverseEntries.Add(MoveTemp(Entry));
		}
		Snapshot.RecentChat.Reserve(ReverseEntries.Num());
		for (int32 Index = ReverseEntries.Num() - 1; Index >= 0; --Index)
		{
			Snapshot.RecentChat.Add(MoveTemp(ReverseEntries[Index]));
		}
	}

	return Snapshot;
}

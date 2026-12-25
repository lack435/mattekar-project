#include "AcGamepadControlsDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcGamepadControls.h"
#include "AcSettingsModel.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"

static TAutoConsoleVariable<int32> CVarGamepadControls(TEXT("ac.Gamepad.Controls"), -1,
	TEXT("The controls picture the first time a gamepad is used in the world (#9506): -1 automatic (once per computer, in a ")
	TEXT("player's game), 0 never, 1 whenever a gamepad is first used in this run (review and tooling; it records nothing)."),
	ECVF_Default);

bool FAcGamepadControlsNotice::Update(const FInputs& Inputs, float DeltaSeconds)
{
	/** The pad has moved the character a little by then, so the player is in and looking. */
	static constexpr float CalmBefore = 2.5f;
	bHurt = Inputs.Health < LastHealth;
	LastHealth = Inputs.Health;
	if (Inputs.bSeen || !Inputs.bPadPlays || !Inputs.bAtPeace || bHurt)
	{
		CalmSeconds = 0.0f;
		return false;
	}
	CalmSeconds += DeltaSeconds;
	return CalmSeconds >= CalmBefore;
}

void UAcGamepadControlsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
}

void UAcGamepadControlsDomain::Deinitialize()
{
	OnBridgeLost();
	TeleportGate = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadControlsDomain::OnBridgeLost()
{
	Notice = {};
	if (AcGamepadControls::IsOpen() && !AcGamepadControls::IsOverMenu())
	{
		AcGamepadControls::Close();
	}
}

void UAcGamepadControlsDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!AcGamepad::IsEnabled())
	{
		OnBridgeLost();
		return;
	}
	UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const UAcUiModel* const Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	const UMattekarPlayerSettings* const Settings = UMattekarPlayerSettings::Get();
	const int32 Override = CVarGamepadControls.GetValueOnGameThread();
	// As the other first-run notices: the editor's settings are the developer's, and automation runs unattended.
	const bool bPlayersGame = !GIsEditor && !FApp::IsUnattended();
	// The window cursor or a trigger's slots have the pad's buttons, before the picture could: the player is busy.
	const bool bBusy = Input && (Input->GetGamepadCursor().IsOn() || Input->GetGamepadWheel().IsOpen() ||
		Input->GetGamepadCrosses().GetSet() != EAcGamepadCrossSet::None);
	FAcGamepadControlsNotice::FInputs Now;
	Now.bPadPlays = Ctx.bInWorld && Input && Input->GetLastInputDevice() == EAcInputDevice::Gamepad &&
		!bBusy && Input->CanUseGamepadCrosses() &&
		!(TeleportGate && TeleportGate->IsHolding());
	Now.bAtPeace = Input && Input->GetCombatMode() == EAcInputCombatModes::Peace;
	Now.bSeen = AcGamepadControls::IsSeen() || Override == 0 ||
		(Override < 0 && (!bPlayersGame || !Settings || Settings->IsGamepadControlsSeen()));
	Now.Health = Model && Model->GetVitals().bValid ? Model->GetVitals().HealthCurrent : 0.0f;
	const bool bShow = Notice.Update(Now, Dt);
	if (AcGamepadControls::IsOpen() && !AcGamepadControls::IsOverMenu())
	{
		// A nudge of the mouse does not take it down: a fight, a menu or leaving does.
		const bool bStays = Ctx.bInWorld && Now.bAtPeace && !Notice.IsHurt() && !bBusy && Input->CanUseGamepadCrosses() &&
			!(TeleportGate && TeleportGate->IsHolding());
		if (!bStays)
		{
			UE_LOG(LogAcUi, Log, TEXT("Gamepad controls: the picture gives way (at peace %d, hurt %d, health %.0f, game input %d)"),
				Now.bAtPeace, Notice.IsHurt(), Now.Health, Input->CanUseGamepadCrosses());
			AcGamepadControls::Close();
		}
	}
	else if (bShow && !AcGamepadControls::IsOpen())
	{
		const UWorld* const World = Subsystem->GetWorld();
		const UGameInstance* const Game = World ? World->GetGameInstance() : nullptr;
		const UMattekarSettingsSubsystem* const Shell = Game ? Game->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		if (UGameViewportClient* const Viewport = Game ? Game->GetGameViewportClient() : nullptr; Viewport && Shell &&
			Shell->GetSettingsModel())
		{
			AcGamepadControls::Open(Viewport, Shell->GetSettingsModel()->GetCommittedBindings(), false);
		}
	}
	if (AcGamepadControls::IsSeen() && Override < 0 && bPlayersGame && Settings && !Settings->IsGamepadControlsSeen())
	{
		RememberSeen();
	}
}

void UAcGamepadControlsDomain::RememberSeen() const
{
	const UWorld* const World = Subsystem->GetWorld();
	const UGameInstance* const Game = World ? World->GetGameInstance() : nullptr;
	const UMattekarSettingsSubsystem* const Shell = Game ? Game->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (!Shell || !Shell->IsDraftSettled())
	{
		// Settings is open with changes previewed, which a save now would keep: later.
		return;
	}
	UMattekarPlayerSettings* const Settings = UMattekarPlayerSettings::Get();
	Settings->SetGamepadControlsSeen(true);
	FString Error;
	if (!Settings->SaveValidated(Error))
	{
		UE_LOG(LogAcUi, Log, TEXT("Gamepad controls: the picture shown was not remembered (%s); it shows again next session"), *Error);
	}
}

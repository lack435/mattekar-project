#include "MattekarSettingsSubsystem.h"
#include "MattekarSettingsSubsystemInternal.h"
#include "AcBridgeLog.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcSettingsModel.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

void UMattekarSettingsSubsystem::RequestReturnToCharacterSelect()
{
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
	if (Input != nullptr && Bridge->WasLastFrameInWorld() && Input->RequestLogoff())
	{
		if (SettingsModel != nullptr)
		{
			SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
				"ReturningToCharacterSelect", "Returning to Character Select..."));
			// A navigation acknowledgement, not a result to carry forward. The menu closes
			// immediately and the player sees the world transition itself, so acknowledge
			// this status here -- otherwise the #435 preservation would keep it unseen and
			// surface it, stale, the next time settings opens in the pre-world.
			SettingsModel->MarkStatusPresented();
		}
		CloseSystemMenu();
		return;
	}
	if (SettingsModel != nullptr)
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
			"CharacterSelectRequestRejected",
			"The game client did not accept the Character Select request."));
	}
}

void UMattekarSettingsSubsystem::RequestQuitDesktop()
{
	BeginQuit(false);
}

bool UMattekarSettingsSubsystem::IsLiveHideModeHost() const
{
	const FString HostPidText = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_HOST_PID"));
	if (HostPidText.IsEmpty())
	{
		return false;
	}
	const uint64 ParsedPid = FCString::Strtoui64(*HostPidText, nullptr, 10);
	return ParsedPid > 0 && ParsedPid <= MAX_uint32 &&
		FPlatformProcess::IsApplicationRunning(static_cast<uint32>(ParsedPid));
}

void UMattekarSettingsSubsystem::BeginQuit(bool bFromWindowClose)
{
	if (bQuitWaitingForPreWorld)
	{
		return;
	}
	bQuitRecoveryPending = false;
	bShutdownRequestPublished = false;
	bQuitFromWindowClose = bFromWindowClose;
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->RequestNativeQuit())
	{
		return;
	}
	UAcPreWorldModel* PreWorld = Bridge != nullptr ? Bridge->GetPreWorldModel() : nullptr;
	const bool bAtPreWorld = PreWorld != nullptr && PreWorld->IsConnected() &&
		(PreWorld->GetMode() == EAcPreWorldPresentationMode::CharacterList ||
		 PreWorld->GetMode() == EAcPreWorldPresentationMode::Creating);
	if (bAtPreWorld)
	{
		UAcPreWorldDomain* Domain = Bridge->GetPreWorldDomain();
		if (Domain != nullptr && Domain->RequestShutdown())
		{
			bQuitWaitingForPreWorld = true;
			bShutdownRequestPublished = true;
			QuitDeadlineSeconds = FPlatformTime::Seconds() + 30.0;
			QuitStatusText = NSLOCTEXT("MattekarSettings", "ClosingClientSafely",
				"Closing the game client safely...");
			if (SettingsModel != nullptr) { SettingsModel->SetStatus(QuitStatusText); }
			return;
		}
		EnterQuitRecovery(NSLOCTEXT("MattekarSettings", "CharacterSelectShutdownRefused",
			"Character Select refused the shutdown request."));
		return;
	}
	UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
	if (Bridge != nullptr && Bridge->WasLastFrameInWorld() &&
		Input != nullptr && Input->RequestLogoff())
	{
		bQuitWaitingForPreWorld = true;
		QuitDeadlineSeconds = FPlatformTime::Seconds() + 30.0;
		QuitStatusText = NSLOCTEXT("MattekarSettings", "ReturningBeforeQuit",
			"Returning to Character Select before quitting...");
		if (SettingsModel != nullptr) { SettingsModel->SetStatus(QuitStatusText); }
		return;
	}
	if (Bridge == nullptr || !Bridge->IsBridgeConnected())
	{
		ExitWithUnavailableClientWarning(NSLOCTEXT("MattekarSettings",
			"ClientUnavailableDuringQuit",
			"The game client is unavailable; Mattekar will close without confirming its transition."));
		return;
	}
	EnterQuitRecovery(NSLOCTEXT("MattekarSettings", "ClientLogoffRefused",
		"The game client refused the logoff request."));
}

void UMattekarSettingsSubsystem::EnterQuitRecovery(const FText& ExactState)
{
	bQuitWaitingForPreWorld = false;
	bShutdownRequestPublished = false;
	bQuitRecoveryPending = true;
	QuitStatusText = ExactState;
	UE_LOG(LogAcUi, Warning, TEXT("Graceful Quit recovery: %s"), *ExactState.ToString());
	if (SettingsModel != nullptr) { SettingsModel->SetStatus(ExactState); }
	if (bQuitFromWindowClose)
	{
		bAllowWindowClose = true;
		RequestApplicationExit();
	}
}

void UMattekarSettingsSubsystem::ExitWithUnavailableClientWarning(const FText& ExactState)
{
	bQuitWaitingForPreWorld = false;
	bShutdownRequestPublished = false;
	bQuitRecoveryPending = false;
	QuitStatusText = ExactState;
	if (SettingsModel != nullptr) { SettingsModel->SetStatus(ExactState); }
	UE_LOG(LogAcUi, Warning,
		TEXT("Graceful Quit proceeding without a readable client; live_hide_host=%d state=%s"),
		IsLiveHideModeHost() ? 1 : 0, *ExactState.ToString());
	bAllowWindowClose = true;
	RequestApplicationExit();
}

void UMattekarSettingsSubsystem::RequestApplicationExit()
{
#if WITH_EDITOR
	if (GIsEditor && GEditor != nullptr && GEditor->PlayWorld != nullptr)
	{
		UE_LOG(LogAcUi, Display,
			TEXT("Graceful Quit ending PIE before editor teardown"));
		GEditor->RequestEndPlayMap();
		return;
	}
#endif
	FPlatformMisc::RequestExit(false);
}

void UMattekarSettingsSubsystem::RetryQuitDesktop()
{
	if (!bQuitRecoveryPending)
	{
		return;
	}
	bQuitRecoveryPending = false;
	bQuitFromWindowClose = false;
	BeginQuit(false);
}

void UMattekarSettingsSubsystem::ResumeAfterQuitFailure()
{
	bQuitWaitingForPreWorld = false;
	bShutdownRequestPublished = false;
	bQuitRecoveryPending = false;
	bQuitFromWindowClose = false;
	QuitStatusText = FText::GetEmpty();
	if (SettingsModel != nullptr) { SettingsModel->SetStatus(FText::GetEmpty()); }
	CloseSystemMenu();
}

void UMattekarSettingsSubsystem::ExitAnyway()
{
	bAllowWindowClose = true;
	UE_LOG(LogAcUi, Warning,
		TEXT("Player chose Exit Anyway after graceful client transition was not confirmed"));
	RequestApplicationExit();
}

void UMattekarSettingsSubsystem::CompleteGracefulClientShutdown()
{
	bQuitWaitingForPreWorld = false;
	bShutdownRequestPublished = false;
	bQuitRecoveryPending = false;
	bAllowWindowClose = true;
	UE_LOG(LogAcUi, Display,
		TEXT("Graceful client shutdown completed; closing Mattekar"));
	RequestApplicationExit();
}

bool UMattekarSettingsSubsystem::IsQuitRecoveryPending() const
{
	return bQuitRecoveryPending;
}

FText UMattekarSettingsSubsystem::GetQuitStatusText() const
{
	return QuitStatusText;
}

#if WITH_EDITOR
void UMattekarSettingsSubsystem::SimulateQuitFailureForVerification()
{
	bQuitFromWindowClose = false;
	EnterQuitRecovery(NSLOCTEXT("MattekarSettings", "VerificationQuitUnconfirmed",
		"Verification: the game client transition was not confirmed."));
}
#endif

#include "AcChatDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcChatSettingsWidget.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/ConfigCacheIni.h"

// ADR 0046 P3-27c (Chat Settings): the player's own colour for each kind of chat line, which wins over the
// theme in both contrasts, saved with the player's other UI settings (MattekarUser.ini [Mattekar.ChatColors],
// machine scope) and never while tooling acts or the layout session is read-only; and the Chat Settings
// window (panel id ChatSettings) that picks them. Its combat options (#2114, [Mattekar.ChatCombat]) are
// saved and restored with the colours.

FLinearColor UAcChatDomain::GetLineColor(EAcChatKind Kind, int32 ChatType, bool bHighContrast) const
{
	if (const FColor* Color = ColorOverrides.Find(Kind))
	{
		return FLinearColor(*Color);
	}
	return AcUiTheme::GetShared()->Get(AcChatColors::TokenFor(Kind, ChatType), bHighContrast);
}

FConfigFile* UAcChatDomain::GetColorConfig() const
{
	if (bUseTestColorConfig)
	{
		return TestColorConfig;
	}
	if (Subsystem == nullptr || GConfig == nullptr)
	{
		// No bridge (a test without its own file): nothing is read or saved.
		return nullptr;
	}
	return GConfig->Find(UMattekarPlayerSettings::GetUserConfigFilename());
}

void UAcChatDomain::SetColorConfigForTesting(FConfigFile* File)
{
	bUseTestColorConfig = true;
	TestColorConfig = File;
	LoadKindColors();
}

void UAcChatDomain::LoadKindColors()
{
	bColorsUnsaved = false;
	TArray<FString> Warnings;
	if (const FConfigFile* File = GetColorConfig())
	{
		ColorOverrides.Load(*File, Warnings);
		CombatOptions.Load(*File);
	}
	else
	{
		ColorOverrides.ResetAll();
		CombatOptions = FAcChatCombatOptions();
	}
	SavedColorOverrides = ColorOverrides;
	SavedCombatOptions = CombatOptions;
	for (const FString& Warning : Warnings)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Chat colours: %s"), *Warning);
	}
	ChatColorsChanged.Broadcast();
}

void UAcChatDomain::RestoreSavedKindColors()
{
	LoadKindColors();
}

bool UAcChatDomain::IsColorWriteBlocked() const
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		return true;
	}
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	return WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsSessionReadOnly();
}

void UAcChatDomain::CommitKindColors()
{
	bColorsUnsaved = false;
	if (!IsColorWriteBlocked())
	{
		if (FConfigFile* File = GetColorConfig())
		{
			SavedColorOverrides.Save(*File);
			SavedCombatOptions.Save(*File);
			FString FlushError;
			if (!bUseTestColorConfig && !UMattekarPlayerSettings::FlushUserConfig(FlushError))
			{
				// The settings still apply; the next change tries the save again.
				UE_LOG(LogAcUi, Warning, TEXT("Chat Settings were not saved: %s"), *FlushError);
				bColorsUnsaved = true;
			}
		}
	}
	ChatColorsChanged.Broadcast();
}

bool UAcChatDomain::SetKindColor(EAcChatKind Kind, const FColor& Color, bool bCommit)
{
	const bool bChanged = ColorOverrides.Set(Kind, Color);
	// Commit only this choice, never other kinds changed by tooling or an unfinished drag.
	const bool bSavedChanged = bCommit && !IsColorWriteBlocked() && SavedColorOverrides.Set(Kind, Color);
	bColorsUnsaved |= bChanged;
	if (bCommit && (bColorsUnsaved || bSavedChanged))
	{
		// A drag's end commits its colour even when its last move changed nothing.
		CommitKindColors();
	}
	else if (bChanged)
	{
		ChatColorsChanged.Broadcast();
	}
	return bChanged;
}

bool UAcChatDomain::HasKindColorToReset(EAcChatKind Kind) const
{
	return ColorOverrides.Find(Kind) || SavedColorOverrides.Find(Kind);
}

bool UAcChatDomain::HasKindColorsToReset() const
{
	return !ColorOverrides.IsEmpty() || !SavedColorOverrides.IsEmpty();
}

bool UAcChatDomain::ResetKindColor(EAcChatKind Kind)
{
	const bool bChanged = ColorOverrides.Reset(Kind);
	const bool bSavedChanged = !IsColorWriteBlocked() && SavedColorOverrides.Reset(Kind);
	if (!bChanged && !bSavedChanged)
	{
		return false;
	}
	CommitKindColors();
	return true;
}

bool UAcChatDomain::SetCombatOptions(const FAcChatCombatOptions& Options)
{
	if (Options == CombatOptions)
	{
		return false;
	}
	CombatOptions = Options;
	// Only the player's own change is saved: a tooling or read-only session's change lasts the session,
	// and a later color commit saves the options as last saved, not it.
	if (!IsColorWriteBlocked())
	{
		SavedCombatOptions = Options;
	}
	CommitKindColors();
	return true;
}

bool UAcChatDomain::ResetAllKindColors()
{
	const bool bChanged = ColorOverrides.ResetAll();
	const bool bSavedChanged = !IsColorWriteBlocked() && SavedColorOverrides.ResetAll();
	if (!bChanged && !bSavedChanged)
	{
		return false;
	}
	CommitKindColors();
	return true;
}

//~ The Chat Settings window

void UAcChatDomain::RegisterChatSettingsHooks(UAcUiWindowManager& WindowManager)
{
	const TWeakObjectPtr<UAcChatDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		(void)Tab;
		Outcome.Via = TEXT("UAcChatDomain::OpenChatSettings");
		return Weak.IsValid() && Weak->OpenChatSettings();
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (!Weak.IsValid() || Weak->SettingsWindow == nullptr)
		{
			return false;
		}
		Weak->CloseChatSettings();
		Outcome.Via = TEXT("UAcChatDomain::CloseChatSettings");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (!Weak.IsValid())
		{
			return false;
		}
		if (Weak->IsChatSettingsOpen())
		{
			Weak->CloseChatSettings();
			Outcome.Via = TEXT("UAcChatDomain::CloseChatSettings");
			return true;
		}
		Outcome.Via = TEXT("UAcChatDomain::OpenChatSettings");
		return Weak->OpenChatSettings();
	};
	WindowManager.RegisterWindowHooks(TEXT("ChatSettings"), MoveTemp(Hooks));
}

bool UAcChatDomain::OpenChatSettings(const EAcChatKind* Kind)
{
	if (SettingsWindow == nullptr)
	{
		UWorld* World = GetWidgetWorld();
		if (World == nullptr || (TestWorld == nullptr && (GEngine == nullptr || GEngine->GameViewport == nullptr)))
		{
			return false;
		}
		SettingsWindow = CreateWidget<UAcChatSettingsWidget>(World, UAcChatSettingsWidget::StaticClass());
		if (SettingsWindow == nullptr)
		{
			return false;
		}
		SettingsWindow->SetChatDomain(this);
		if (TestWindowManager != nullptr)
		{
			TestWindowManager->Present(SettingsWindow);
		}
		else
		{
			UAcUiWindowManager::PresentIn(Subsystem, SettingsWindow);
		}
	}
	if (Kind != nullptr)
	{
		SettingsWindow->SelectKind(*Kind);
	}
	SettingsWindow->SetSettingsOpen(true);
	return true;
}

void UAcChatDomain::CloseChatSettings()
{
	if (SettingsWindow != nullptr)
	{
		SettingsWindow->SetSettingsOpen(false);
	}
}

bool UAcChatDomain::IsChatSettingsOpen() const
{
	return SettingsWindow != nullptr && SettingsWindow->IsSettingsOpen();
}

void UAcChatDomain::CloseSettingsWindow()
{
	if (SettingsWindow != nullptr)
	{
		SettingsWindow->SetSettingsOpen(false);
		SettingsWindow->RemoveFromParent();
		SettingsWindow->SetChatDomain(nullptr);
		SettingsWindow = nullptr;
	}
}

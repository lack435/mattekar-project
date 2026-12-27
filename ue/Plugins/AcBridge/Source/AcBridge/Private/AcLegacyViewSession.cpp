#include "AcLegacyViewDomain.h"

#include "AcBridgeSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarSettingsSubsystem.h"

void UAcLegacyViewDomain::InitializeSessionViewChoice(UAcBridgeSubsystem& Owner)
{
	const UWorld* World = Owner.GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	SessionSettings = GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
}

void UAcLegacyViewDomain::RememberSessionViewChoice(bool bOriginal)
{
	if (SessionSettings)
	{
		SessionSettings->SetOriginalViewSelectedForSession(bOriginal);
	}
	bResumeSessionViewPending = false;
	bResumingSessionView = false;
}

bool UAcLegacyViewDomain::IsOriginalViewStanding() const
{
	if (Mode == EAcLegacyViewMode::Original)
	{
		return true;
	}
	return SessionSettings && SessionSettings->IsOriginalViewSelectedForSession() && IsEnabled() &&
		(!bLatestInWorld || bResumeSessionViewPending ||
			(bResumingSessionView && (bEmulationEntryPending || Mode == EAcLegacyViewMode::WaitingForFreshFrame)));
}

void UAcLegacyViewDomain::TickSessionViewChoice(bool bInWorld, bool bEnteringWorld)
{
	if (!SessionSettings || !SessionSettings->IsOriginalViewSelectedForSession())
	{
		bResumeSessionViewPending = false;
		return;
	}
	if (!bInWorld || bEnteringWorld)
	{
		bResumeSessionViewPending = true;
	}
	if (bInWorld && bResumeSessionViewPending && Mode == EAcLegacyViewMode::Remastered &&
		!bEmulationEntryPending && CanResumeSessionView())
	{
		// Readiness refusals are silent. Once admitted, one ordinary entry owns its
		// existing deadline and fallback; do not retry a failed entry every frame.
		bResumeSessionViewPending = false;
		bResumingSessionView = RequestEnter();
	}
}

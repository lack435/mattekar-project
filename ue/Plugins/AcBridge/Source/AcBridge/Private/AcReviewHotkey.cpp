#include "AcReviewHotkey.h"

#include "AcSettingsModel.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "MattekarSettingsSubsystem.h"

bool AcReviewHotkey::WasPressed(UWorld* World, const FKey& Key, bool bShifted)
{
#if !UE_BUILD_SHIPPING
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Controller || !Controller->WasInputKeyJustPressed(Key))
	{
		return false;
	}
	if ((Controller->IsInputKeyDown(EKeys::LeftShift) || Controller->IsInputKeyDown(EKeys::RightShift)) != bShifted)
	{
		return false;
	}
	const UGameInstance* GameInstance = World->GetGameInstance();
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	const UAcSettingsModel* Model = Settings ? Settings->GetSettingsModel() : nullptr;
	return !(Model && Model->GetCommittedBindings().Entries.ContainsByPredicate([&Key](const FAcInputBindingEntry& Entry)
		{ return Entry.Chord.IsValid() && Entry.Chord.Key == Key; }));
#else
	return false;
#endif
}

#include "AcUiModLogic.h"

#include "AcUiModel.h"
#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "TimerManager.h"

UWorld* UAcUiModLogic::GetWorld() const
{
	// Not Super's: that would tell the Blueprint editor this class has no world, and hide timers and delays.
	return HasAnyFlags(RF_ClassDefaultObject) || !GetOuter() ? nullptr : GetOuter()->GetWorld();
}

UAcUiModel* UAcUiModLogic::GetUiModel() const
{
	return UiModel.Get();
}

void UAcUiModLogic::Start(UAcUiModel* InModel)
{
	UiModel = InModel;
	OnStarted();
}

void UAcUiModLogic::EnterWorld()
{
	if (!bInWorld)
	{
		bInWorld = true;
		OnEnteredWorld();
	}
}

void UAcUiModLogic::LeaveWorld()
{
	if (bInWorld)
	{
		OnLeftWorld();
		bInWorld = false;
	}
}

void UAcUiModLogic::Stop()
{
	LeaveWorld();
	OnStopped();
	if (UAcUiModel* Model = UiModel.Get())
	{
		Model->ReleaseModObject(*this);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearAllTimersForObject(this);
		World->GetLatentActionManager().RemoveActionsForObject(this);
	}
	// Events it bound itself (OnVitalsChanged and the like) hold it weakly: none reaches a garbage object.
	MarkAsGarbage();
}

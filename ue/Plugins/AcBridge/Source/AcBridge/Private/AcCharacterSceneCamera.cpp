#include "AcCharacterSceneCamera.h"

#include "AcBridgeSubsystem.h"
#include "AcFarTerrainDomain.h"
#include "AcGroundWindow.h"
#include "AcWorldStreamer.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

ACameraActor* AcCharacterSceneCamera::Spawn(UWorld& World)
{
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	ACameraActor* Camera = World.SpawnActor<ACameraActor>(Params);
	if (!Camera)
	{
		return nullptr;
	}
	// The lighting controller's volume grades and exposes every view, this one too.
	UCameraComponent& Eye = *Camera->GetCameraComponent();
	Eye.SetConstraintAspectRatio(false);
	// The angle is a 16:9 screen's, and every screen keeps its height.
	Eye.SetAspectRatio(16.0f / 9.0f);
	Eye.bOverrideAspectRatioAxisConstraint = true;
	Eye.AspectRatioAxisConstraint = AspectRatio_MaintainYFOV;
	// No depth of field: the clouds are drawn after it, with a hard edge round everything it blurs against the sky.
	return Camera;
}

void AcCharacterSceneCamera::HideOtherGround(APlayerController& Controller, uint32 Landblock, UAcBridgeSubsystem& Bridge)
{
	Controller.HiddenPrimitiveComponents.Reset();
	const int32 Radius = AcGroundWindow::GetVisibleRadius();
	if (const UAcWorldStreamer* Streamer = Bridge.GetDomain<UAcWorldStreamer>())
	{
		Streamer->AppendTerrainBeyond(Landblock, Radius, Controller.HiddenPrimitiveComponents);
	}
	if (const UAcFarTerrainDomain* FarGround = Bridge.GetDomain<UAcFarTerrainDomain>())
	{
		FarGround->AppendTilesBeyond(Landblock, Radius, Controller.HiddenPrimitiveComponents);
	}
}

void AcCharacterSceneCamera::Retire(ACameraActor& Camera, AActor* PreviousView)
{
	const UWorld* World = Camera.GetWorld();
	if (APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr)
	{
		Controller->HiddenPrimitiveComponents.Reset();
		if (Controller->GetViewTarget() == &Camera)
		{
			Controller->SetViewTarget(PreviousView ? PreviousView : Controller);
		}
	}
	Camera.Destroy();
}

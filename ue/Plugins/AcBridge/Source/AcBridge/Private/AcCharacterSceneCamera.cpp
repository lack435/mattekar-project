#include "AcCharacterSceneCamera.h"

#include "AcCharacterSceneSpots.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"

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
	Eye.PostProcessSettings.bOverride_DepthOfFieldFstop = true;
	Eye.PostProcessSettings.bOverride_DepthOfFieldFocalDistance = true;
	return Camera;
}

void AcCharacterSceneCamera::SetLens(ACameraActor& Camera, const FAcCharacterSceneView& View, float WholeFocus)
{
	/** An opening so small that the street is as sharp as what stands on it. */
	static constexpr float WholeFstop = 22.0f;
	UCameraComponent& Eye = *Camera.GetCameraComponent();
	Eye.PostProcessSettings.DepthOfFieldFocalDistance = static_cast<float>(View.Distance);
	// By ratio, as a lens's stops go.
	Eye.PostProcessSettings.DepthOfFieldFstop =
		View.Fstop * FMath::Pow(WholeFstop / View.Fstop, FMath::Clamp(WholeFocus, 0.0f, 1.0f));
	Eye.SetFieldOfView(static_cast<float>(View.FieldOfView));
}

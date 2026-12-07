#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"

// Where the kettle's rope hangs from the lashing, in the kit's frame (art-lab tripod.py HANG).
static const FVector KettleHang(0, 1, 281);
// The kit's parts that hang from it follow the poles and lashing (oak, dark) in PropParts.
static constexpr int32 FirstHangingPart = 2;
// Close enough that a sway of a few centimetres can be seen.
static constexpr double KettleSwayReachCm = 4000.;

void UAcAuthoredPropComponent::UpdateHangingKettle(bool bEnabled)
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::CookingTripod || Parts.Num() <= FirstHangingPart) { return; }
	const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	const FTransform Mount = PartMount();
	if (!bEnabled || !Camera ||
		FVector::DistSquared(Camera->GetCameraLocation(), Source->GetComponentLocation()) > KettleSwayReachCm * KettleSwayReachCm)
	{
		// Out of reach it hangs straight, not frozen mid-swing.
		if (bKettleSwaying)
		{
			for (int32 Index = FirstHangingPart; Index < Parts.Num(); ++Index) { Parts[Index]->SetRelativeTransform(Mount); }
			bKettleSwaying = false;
		}
		return;
	}
	bKettleSwaying = true;
	// The kettle swings a degree or so about its rope's hang point, never quite repeating; each
	// placement on its own clock.
	const FVector Where = Source->GetComponentLocation();
	const double Clock = UE_TWO_PI * FMath::Frac(Where.X * .0137 + Where.Y * .0291);
	const double Time = GetWorld()->GetTimeSeconds();
	const double Pitch = 1.1 * FMath::Sin(UE_TWO_PI * Time / 2.7 + Clock) + .3 * FMath::Sin(UE_TWO_PI * Time / 6.1 + 2. * Clock);
	const double Roll = .8 * FMath::Sin(UE_TWO_PI * Time / 3.3 + 3. * Clock);
	const FQuat Sway = FRotator(Pitch, 0, Roll).Quaternion();
	const FTransform Swing(Sway, KettleHang - Sway.RotateVector(KettleHang));
	for (int32 Index = FirstHangingPart; Index < Parts.Num(); ++Index)
	{
		Parts[Index]->SetRelativeTransform(Swing * Mount);
	}
}

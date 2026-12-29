#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "UObject/WeakObjectPtr.h"
#include "Util/AcConsoleVariableOverride.h"

class AActor;
class ACameraActor;
class ULocalLightComponent;
class UWorld;

/**
 * Tier-aware local VSM shadow overrides for character scenes (#9738): keeps SamplesPerRayLocal at 4 on every
 * tier to prevent horizontal grazing-wall banding (e.g. Timaru's great hall) while scaling RayCountLocal by
 * sg.ShadowQuality instead of forcing 7x8 (56 samples/pixel) everywhere.
 */
class FAcCharacterSceneLampShadows
{
public:
	static void ResolveForTier(
		int32 ShadowQuality, const TCHAR*& OutRayCount, const TCHAR*& OutSamplesPerRay, const TCHAR*& OutLodBias);

	void Sync();
	void Restore();
	/**
	 * Coarser lamp shadows while a place comes in (#10179), then finer again until they are as they were. A place's lamps can
	 * ask for more shadow pages than the pool holds, and the engine makes them coarser only some frames later.
	 */
	void Coarsen(const UWorld& World, bool bPlaceComesIn, float DeltaSeconds);
	/** How much coarser a new place's lamp shadows start, for a view that draws this many pixels: 0 where all its pages fit. */
	static float FindCoarseness(double DrawnPixels, int32 PoolPages);

private:
	FAcConsoleVariableOverride Overrides[3];
	/** What is added to the lamps' shadow resolution bias now: each 1 halves the pages they ask for. */
	float Coarseness = 0.0f;
	int32 AppliedQuality = INDEX_NONE;
	bool bApplied = false;
};

/**
 * Suppresses shadow-casting world local lights that cannot illuminate any visible pixel in a character scene
 * (#9738): lights wholly outside the padded camera frustum, or trapped behind opaque buildings, closed interiors
 * or terrain on ECC_Camera. Unshadowed lights (including UAcWinterWindowLightComponent) are left untouched.
 * Tracks every light it hides via bHiddenInGame and restores them on view change or scene exit.
 */
class FAcCharacterSceneWorldLights
{
public:
	struct FFrustum
	{
		FVector Eye = FVector::ZeroVector;
		FVector Forward = FVector::ForwardVector;
		FVector Right = FVector::RightVector;
		FVector Up = FVector::UpVector;
		double TanHalfH = 1.0;
		double TanHalfV = 1.0;
		/** Inward-pointing unit normals for Near, Left, Right, Bottom and Top planes passing through Eye. */
		FVector Planes[5] = {
			FVector::ForwardVector,
			FVector::ForwardVector,
			FVector::ForwardVector,
			FVector::ForwardVector,
			FVector::ForwardVector,
		};

		static FFrustum Build(const FVector& InEye, const FRotator& Rotation, double FieldOfViewDeg, double Aspect,
			double PadDeg = 6.0);
		bool IntersectsSphere(const FVector& Center, double Radius) const;
		bool ContainsPoint(const FVector& Point) const;
	};

	/** True when Light may illuminate a visible pixel from Frustum (false -> safe to hide during the scene). */
	static bool CanAffectView(const UWorld& World, const FFrustum& Frustum, const ULocalLightComponent& Light,
		TConstArrayView<const AActor*> IgnoredActors);

	/** Evaluates shadow-casting world local lights against Camera, hiding occluded/off-frustum ones and restoring visible ones. */
	void Update(UWorld& World, const ACameraActor& Camera, const AActor* RigActor,
		TConstArrayView<const AActor*> FigureActors, double NowSeconds, bool bForce = false);

	/** Restores suppressed lights immediately when ac.CharacterScene.CullWorldLights is disabled. */
	void SyncEnabled();

	/** Restores every light suppressed by this helper. */
	void Restore();

	int32 GetSuppressedCount() const { return Suppressed.Num(); }

private:
	struct FCachedLightState
	{
		FVector Location = FVector::ZeroVector;
		FVector Forward = FVector::ForwardVector;
		float Radius = 0.0f;
		float OuterConeAngle = 0.0f;

		static FCachedLightState Capture(const ULocalLightComponent& Light);
		bool Matches(const FCachedLightState& Other) const;
	};

	TSet<TWeakObjectPtr<ULocalLightComponent>> Suppressed;
	TMap<TWeakObjectPtr<ULocalLightComponent>, FCachedLightState> Evaluated;
	FVector LastEye = FVector::ZeroVector;
	FRotator LastRotation = FRotator::ZeroRotator;
	double LastFov = 0.0;
	double LastAspect = 0.0;
	double LastEvalSeconds = -1.0;
	bool bHasCamera = false;
};

#pragma once

#include "UObject/Object.h"
#include "Math/RandomStream.h"
#include "Util/AcSkyMath.h"

#include "AcRemasteredSky.generated.h"

class AActor;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTexture2D;
class UWorld;

/** The moons as the night sky sees them this frame (#1832): up to two sky directions (UE space,
 *  ground -> moon) with their light weight (visibility x brightness x phase; 0 = absent). A bright
 *  moon washes out the faint stars near it and dims the galactic band. */
struct FAcSkyMoonGlare
{
	FVector Direction[2] = { FVector::ZeroVector, FVector::ZeroVector };
	float Weight[2] = { 0.0f, 0.0f };
};

/**
 * The Remastered night sky (issue #1832, ADR 0027 section 13): the authored `remastered-sky` set --
 * a star catalogue drawn as screen-sized points (twinkling, with sparkle spikes on the brightest)
 * and a galactic dust band on a sky sphere -- turning once per game day about the AC north axis
 * from the client day fraction, plus occasional shooting stars and rare fireballs. Presentation
 * only: it reads the client's star-layer fade and clock and never creates anything targetable.
 * Reduce Environmental Motion stills the twinkle and stops the meteors. Owned by UAcSkyStars, which
 * falls back to the retail star layer whenever this set is not in Content.
 */
UCLASS()
class UAcRemasteredSky final : public UObject
{
	GENERATED_BODY()

public:
	/** Load the authored set once; true when the catalogue, dust map and materials are present. */
	bool IsAvailable();
	/** One outdoor frame at the given star-layer fade (0..1). DayFraction < 0 = the clock is
	 *  unavailable this frame (the sky holds its last orientation). */
	void Update(UWorld& World, const FVector& CameraLocation, float Envelope, float DayFraction,
		const FAcSkyMoonGlare& Moons);
	void Hide();

private:
	bool LoadCatalogue();
	bool EnsureRig(UWorld& World);
	void UpdateMeteors(UWorld& World, const FVector& CameraLocation, float DistanceCm, float Envelope,
		bool bReducedMotion);
	void PlaceMeteor(int32 Slot, const FVector& CameraLocation, float DistanceCm);
	/** Development captures (ac.SkyMeteorNow 3/4): start the path where the camera looks. */
	static void AimMeteorAtView(UWorld& World, AcSkyMath::FAcMeteorPath& Path);

	/** One authored star: UE-space direction in the sky frame (day fraction 0), flux (m = 0 is 1),
	 *  linear colour (max channel 1) and a twinkle seed. */
	struct FAcAuthoredStar
	{
		FVector Direction = FVector::ZeroVector;
		float Flux = 0.0f;
		FLinearColor Color = FLinearColor::White;
		float Seed = 0.0f;
	};
	TArray<FAcAuthoredStar> Stars;

	struct FAcActiveMeteor
	{
		AcSkyMath::FAcMeteorPath Path;
		double StartSeconds = 0.0;
		bool bActive = false;
	};
	static constexpr int32 MeteorSlots = 3;
	FAcActiveMeteor Meteors[MeteorSlots];
	double NextMeteorSeconds = -1.0;
	FRandomStream MeteorRandom{ 0x1832 };

	UPROPERTY(Transient)
	TObjectPtr<AActor> Rig = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> StarMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> DustSphere = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> MeteorMeshes;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> MeteorMids;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> StarMid = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DustMid = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> StarMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> DustMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> MeteorMaterial = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> DustTexture = nullptr;

	/** Last valid sky orientation (turns), held while the clock is unavailable. */
	float RotationTurns = 0.0f;
	bool bLoadAttempted = false;
	bool bAvailable = false;
};

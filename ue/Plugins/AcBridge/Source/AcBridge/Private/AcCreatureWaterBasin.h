#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "UObject/NameTypes.h"
#include "Math/TransformNonVectorized.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "ProceduralMeshComponent.h"

/** Rim and local axes from the water golem's bind pose. */
struct FAcWaterBasinPose
{
	FName Bone = NAME_None;
	FTransform BoneWorld = FTransform::Identity;
	FVector LocalCenter = FVector::ZeroVector;
	FVector LocalUp = FVector::UpVector;
	FVector LocalRight = FVector::ForwardVector;
	FVector LocalForward = FVector::RightVector;
	float RadiusCm = 15.0f;
	float SloshHz = 1.0f;
};

/** World-space releases for NS_AcCreatureWaterAura. Zero intensity when the lip is quiet. */
struct FAcWaterSplashSource
{
	FVector WorldPosition = FVector::ZeroVector;
	FVector WorldVelocity = FVector::ZeroVector;
	float Intensity = 0.0f;
	float Phase = 0.0f;
	float RadiusCm = 8.0f;
	float Seed = 0.0f;
	int32 Kind = 0;
};

/** A pocket of suspended water carried by the rig, independent of spray contacts. */
struct FAcWaterSpring
{
	FVector Center = FVector::ZeroVector;
	float Brightness = 0.0f;
};

/** Reusable fixed-topology procedural mesh buffers for falling sheets and impact fans. */
struct FAcWaterBasinMeshBuffers
{
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FVector2D> Uvs;
	TArray<FLinearColor> Colors;
	TArray<FProcMeshTangent> Tangents;
	TArray<int32> Triangles;
	int32 TopologySignature = 0;
};

/** The armature guides the upper flow. Released water follows the position and velocity
 * of the lip when it left it, so a moving wrist sheds a trail in world space. */
class FAcCreatureWaterBasinSim final
{
public:
	static constexpr int32 MaxBasins = 8;
	static constexpr int32 MaxSplashSources = 12;

	void Reset(int32 Seed);
	void Step(TConstArrayView<FAcWaterBasinPose> Poses, double Scale, double Seconds,
		double GroundZ, FAcWaterBasinMeshBuffers& OutMesh);
	TConstArrayView<FAcWaterSplashSource> GetSplashSources() const { return Contacts; }
	TConstArrayView<FAcWaterSpring> GetSprings() const { return Springs; }

private:
	struct FRelease
	{
		double Time = 0.0;
		FVector Position = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Across = FVector::ForwardVector;
	};

	struct FStream
	{
		TArray<FRelease> History;
		void Record(const FRelease& Origin, double Scale);
		FRelease Sample(double Time) const;
		void AppendFootRunoff(FAcWaterBasinMeshBuffers& OutMesh, FAcWaterSplashSource& OutHit, double Side,
			double Radius, double Scale, double Seconds, double Seed, double GroundZ) const;
		void AppendChestFall(FAcWaterBasinMeshBuffers& OutMesh, const FVector& Front,
			double Scale, double Seconds, double Seed, double GroundZ) const;
		void AppendWristFall(FAcWaterBasinMeshBuffers& OutMesh, FAcWaterSplashSource& OutSpray,
			FAcWaterSplashSource& OutHit, const FVector& Front, const FVector& Lip, double Radius,
			double Scale, double Seconds, double Seed, double GroundZ) const;
	};

	TArray<FStream> Streams;
	TArray<FAcWaterSplashSource> Contacts;
	TArray<FAcWaterSpring> Springs;
	double PhaseOffset = 0.0;
};

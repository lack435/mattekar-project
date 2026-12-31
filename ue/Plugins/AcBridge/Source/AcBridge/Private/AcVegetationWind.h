#pragma once

#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Vector.h"

class UStaticMesh;
namespace AcWindWake { struct FState; }

/**
 * The vegetation wind budget (issue #1604). World position offset is the vegetation cost at 4K:
 * a component that evaluates it is drawn again in the velocity pass and redraws its shadow
 * pages, whatever its motion strength or how far away its instances are. The per-instance
 * disable distance only skips the offset maths; the component leaves the velocity pass only
 * when it stops evaluating WPO altogether. So a wind radius is applied at both levels: the
 * instance distance draws the exact edge, and components wholly beyond the radius stop
 * evaluating (UAcVegetationWindDomain). ac.WindCensus reports what is animated around the camera.
 */
namespace AcVegetationWind
{
	/** A component turns wind back off only this far past its radius, so one that straddles the edge does not flip every
	 *  frame as the camera sways. */
	inline constexpr double HysteresisCm = 500.0;

	enum class EClass : uint8
	{
		None,
		Tree,
		GroundCover,
	};

	struct FSetting
	{
		bool bEvaluate = true;
		/** UE's WorldPositionOffsetDisableDistance: 0 = no limit. */
		int32 DisableDistanceCm = 0;
		/** Independent sway limit during burial or branch lift. Zero uses UE's cutoff, negative means still. */
		float WinterWindRadiusCm = 0.0f;
		/** False when WPO only holds a static Winter pose beyond the sway radius (skips velocity and VSM redraws). */
		bool bWritesVelocity = true;
	};

	/** Whether the mesh belongs to an authored WorldArt family whose wind this budget owns. */
	bool IsWindFamily(const FString& MeshPath);
	/** These cloths share the ground-cover radius, but keep their own lighting and indoor motion. */
	bool IsHangingCloth(const FString& MeshPath);
	/**
	 * Classifies authored world art by its family, its name and its own height (the static mesh's
	 * bounds, unscaled): any crown 8 m or taller is a tree, so a new tall family needs no rule here.
	 */
	EClass ClassifyWorldArt(const FString& MeshPath, double MeshHeightCm);
	EClass ClassifyWorldArt(const UStaticMesh& Mesh);
	/** The static mesh's own height in cm, without bounds extensions. */
	double AuthoredHeightCm(const UStaticMesh& Mesh);
	/** Authored biome motion below this strength cannot be seen, so it is not worth WPO. */
	bool HasVisibleMotion(float MotionStrength);
	/** The live ac.vegetation.GroundCoverWindRadiusM in cm: < 0 is the pre-#1604 baseline. */
	float GroundCoverRadiusCm();
	/** The live tree wind radius in cm; zero disables tree wind. */
	float TreeRadiusCm();
	/**
	 * The wind setting for one component whose bounds are BoundsDistanceCm from the camera.
	 * bEvaluating is its current swaying state, for hysteresis at the radius.
	 */
	FSetting Resolve(EClass Class, bool bVisibleMotion, float TreeRadius, float GroundCoverRadius, double BoundsDistanceCm,
		bool bEvaluating, bool bWinterPose = false);
	/** A regional page keeps evaluating as a whole. UE scales its authored instance cutoff. */
	FSetting ResolveRegional(int32 CutoffCm, float EngineScale, bool bWinterBurial,
		double BoundsDistanceCm = 0.0, bool bEvaluating = false);
	/**
	 * What the engine multiplies every instance WPO disable distance by before the GPU sees it: r.ViewDistanceScale
	 * (0.4 at Low view distance; FPrimitiveUniformShaderParametersBuilder::InstanceWorldPositionOffsetDisableDistance).
	 * 0 or above, as the engine clamps it; 1 if it is not finite.
	 */
	float EngineDistanceScale();
	/**
	 * The WorldPositionOffsetDisableDistance that puts the edge DisableDistanceCm from the camera once the engine has
	 * scaled it by EngineScale (#4968): the wind radii are world metres at every view distance, and the shader's fade
	 * (MF_AcBiomeMotion) reads the scaled value. 0, no limit, stays 0.
	 */
	int32 EngineDisableDistance(int32 DisableDistanceCm, float EngineScale);

	/** The most a spell's wake raises a component's wind radius, cm: High's ground-cover radius. */
	inline constexpr float WakeRadiusLimitCm = 8000.0f;
	/** Whether Bounds, from above, reach the one circle round every wake: most components do not, so they need no more. */
	bool IsNearWakes(const FBox2D& Bounds, const AcWindWake::FState& Wakes);
	/**
	 * The wind radius a component whose bounds are Bounds needs for the spell wakes passing through it to show (#4951):
	 * 0 when none reaches it. Otherwise far enough that MF_AcBiomeMotion's camera fade (from 0.55 of the radius) leaves
	 * the wake's stretch inside the bounds untouched, at most WakeRadiusLimitCm. The budget saves its cost where nothing
	 * is happening; a passing bolt is the moment the grass under it must move, wherever the camera stands.
	 */
	float WakeRadiusCm(const FBox& Bounds, const FVector& Camera, const AcWindWake::FState& Wakes);
}

#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcCameraOrbit.h"
#include "AcNativeCamera.h"
#include "AcPresentationFrame.h"
#include "AcStickyEase.h"
#include "AcRetailUserPreferences.h"
#include "AcCameraDomain.generated.h"

class ACameraActor;
class UAcBridgeInput;

/**
 * One-frame camera impulse for the Remastered portal landing. The teleport gate sets it every frame
 * while the landing plays; the camera domain adds it on top of the resolved third-person view for
 * that frame and clears it, so a cancelled or finished arrival leaves nothing behind. Kept as a free
 * function with static storage so the domain's class layout is untouched.
 */
namespace AcCameraArrival
{
	struct FImpulse
	{
		float FovDeltaDeg = 0.0f;
		float RollDeg = 0.0f;
		float DropCm = 0.0f;
		float ExposureEV = 0.0f;
		float TintAmount = 0.0f;
		bool IsZero() const
		{
			return FovDeltaDeg == 0.0f && RollDeg == 0.0f && DropCm == 0.0f && ExposureEV == 0.0f && TintAmount == 0.0f;
		}
	};

	/**
	 * Queue this frame's impulse for the camera of World. TintAmount 0..1 blends the scene colour
	 * toward the portal's violet while the glare recovers. Scoped to World so another PIE world's
	 * camera cannot consume it.
	 */
	ACBRIDGE_API void SetImpulse(const UWorld* World, float FovDeltaDeg, float RollDeg, float DropCm,
		float ExposureEV, float TintAmount = 0.0f);
	/**
	 * Take the queued impulse for World and clear the queue. Called at the START of the camera tick,
	 * before any early return, so a pulse can never wait across a skipped tick and land on a later
	 * ordinary frame. Returns a zero impulse when nothing is queued or it belongs to another world.
	 */
	ACBRIDGE_API FImpulse Consume(const UWorld* World);
	/**
	 * Drop the queued impulse for World (nullptr = every world). Called on portal teardown, arrival
	 * cancellation, bridge loss and camera deinitialisation.
	 */
	ACBRIDGE_API void Clear(const UWorld* World = nullptr);
}
class UAcObjectMirror;
class UAcEffectsDomain;
class UAcCinematicCameraDomain;
enum class EAcDepthOfFieldShot : uint8; // AcDepthOfField.h

/**
 * UE-owned modern third-person camera. It follows the mirrored player's visual
 * reference bounds (not animated bounds or a fixed human-sized offset), supports centered and shoulder views,
 * and resolves camera-only world collision after the streamer has ticked.
 */
UCLASS()
class ACBRIDGE_API UAcCameraDomain : public UAcDomain
{
	GENERATED_BODY()
public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	AActor* GetCameraActor() const;
	/** The camera's present location and field of view without a portal landing's drop and zoom, which UpdateCamera adds itself. */
	bool GetViewWithoutLanding(FVector& OutLocation, float& OutFovDeg) const;
	/** Retail physics cell paired with this tick's interactive Original View pose, or zero. */
	uint32 GetNativeViewerCell() const { return NativeViewerCell; }
	bool IsNativeMapView() const { return bNativeMapView; }

	/**
	 * #2341: whether the view is first person -- the first-person view (#3713), or the follow camera sits
	 * inside the player's fade zone (within ac.CameraFadeEndCm of its pivot: a wall pushing it in), where
	 * the player's own character is faded out. In the free camera only until it has left the head after a
	 * take-off from such a view (#10532). False on the client's own camera and out of world.
	 */
	bool IsFirstPersonView() const { return bFirstPersonView; }

	/**
	 * #7142: while the emulated Original View's entry is pending, this tick also resolved Original View's pose (and
	 * keeps the native viewer running) without applying it. Waiting until the viewer answers; Ready once it has.
	 */
	enum class EOriginalViewEntryPose : uint8
	{
		None,
		Waiting,
		Ready,
	};
	EOriginalViewEntryPose GetOriginalViewEntryPose() const;
	/** Put the ready entry pose on the camera now, so the entry frame is drawn from it. False when none is ready. */
	bool ApplyOriginalViewEntryPose();
	/** Undo ApplyOriginalViewEntryPose: the entry did not show this frame. */
	void RestorePresentedPose();
	/** The presentation changed after this tick (Original View's exit): resolve the camera for it now. */
	void RefreshForPresentation(const FAcFrameContextV2& Ctx);

private:
	friend class FAcCameraEntryPoseTest;
	friend class FAcFreeCameraPictureTest;
	friend class FAcWallClothCameraTest;
	friend class FAcPassablePlacementCameraTest;

	struct FAppliedPose
	{
		FVector Location{ForceInit};
		FRotator Rotation{ForceInit};
		bool bDungeon = false;
		float FovDeg = 90.0f;
		EAcDepthOfFieldShot DepthOfFieldShot{};
		float FocusDistanceCm = 0.0f;
		bool bUseOriginalViewLens = false;
	};
	void ApplyPose(const FAppliedPose& Pose);

	/** FocusDistanceCm is the camera-to-subject distance for the depth of field (0 = none). */
	void UpdateCamera(const FVector& Location, const FRotator& Rotation, bool bDungeon, float FovDeg,
		EAcDepthOfFieldShot DepthOfFieldShot, float FocusDistanceCm, bool bUseOriginalViewLens = false);
	float ResolvePivotHeight(const FAcFrameContextV2& Ctx, float Dt);
	bool ResolveCollision(UWorld* World, const FVector& Pivot, const FVector& Desired,
		AActor* PlayerActor, FVector& OutLocation, float Radius, float SkinCm, float Dt);
	void UpdatePlayerFade(uint32 PlayerGuid, float TargetDissolve, float Dt);
	/** Fade the player for a camera this far from the pivot; true when that is inside the fade zone's end. */
	bool ApplyProximityFade(uint32 PlayerGuid, float PivotDistanceCm, bool bHidePlayer, float Dt);
	void StopNativeViewer() const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects;
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeInput> Input;
	/** While a cinematic path plays it supplies the pose; this domain applies it to its own camera. */
	UPROPERTY(Transient)
	TObjectPtr<UAcCinematicCameraDomain> Cinematic = nullptr;

	TWeakObjectPtr<ACameraActor> Camera;
	bool bViewTargetSet = false;
	bool bHavePivotHeight = false;
	float PivotHeightCm = 0.0f;
	/** How far the camera is held in front of a cloth on the wall that stops it, eased across the cloth's edges. */
	float WallClothPullCm = 0.0f;
	uint32 FadedPlayerGuid = 0;
	float PlayerDissolve = 0.0f;
	bool bFirstPersonView = false;
	bool bCinematicLastFrame = false;
	FAcCameraOrbitYaw OrbitYaw;
	/** #7283 Smooth Melee Turns: the follow yaw turns with the eased body instead of snapping to the sim's sticky turn. */
	FAcStickyEase FollowStickyEase;
	float OriginalViewOrbitYaw = 0.0f;
	TOptional<EAcCameraView> NativeViewerMode;
	uint32 NativeViewerGeneration = 0;
	uint32 NativeViewerCell = 0;
	bool bNativeMapView = false;
	/** This tick ran the pending entry's Original View pose (EOriginalViewEntryPose::Waiting without a pose). */
	bool bResolvedOriginalViewEntryPose = false;
	TOptional<FAppliedPose> OriginalViewEntryPose;
	/** What UpdateCamera last applied, and what it applied before an entry pose replaced it. */
	FAppliedPose LastAppliedPose;
	TOptional<FAppliedPose> PoseBeforeEntry;
	FAcRetailPreferenceReader OriginalViewPreferences;
	float OriginalViewLensDegrees = 90.0f;
	bool bOriginalViewAlignToSlope = true;
	FAcCameraOrbitRig OrbitRig;
	FPresentationSourceEpochV1 OrbitSourceEpoch;
	FVector LastPlayerAbsoluteLocation = FVector::ZeroVector;
	float LastPlayerYaw = 0.0f;
	uint64 LastMovementFrameIndex = 0;
	double LastPlayerMovementSeconds = -1.0;
	double NextCollisionDebugSeconds = 0.0;
};

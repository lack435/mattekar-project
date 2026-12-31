#pragma once

#include "AcDomain.h"
#include "AcCinematicPath.h"
#include "Templates/PimplPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcCinematicCameraDomain.generated.h"

class SViewport;
class UAcBridgeInput;
class UAcObjectMirror;
struct FAcCinematicCleanFeed;

/**
 * Cinematic camera for marketing capture (docs/marketing-capture-plan.md piece 2). While a path plays
 * this domain owns the camera POSE; UAcCameraDomain applies it to its own follow camera actor, so
 * every reader of that actor (rain, shelter, lightning, markers, the audio listener) follows the
 * cinematic view unchanged. Registered before the camera domain (ADR 0010). Driven from the
 * ac.Cine.* console commands; paths are JSON (AcCinematicPath.h, docs/camera.md). It also owns the
 * free camera (fly to a framing and bookmark it) and the clean feed (hide HUD, nameplates and markers).
 */
UCLASS()
class ACBRIDGE_API UAcCinematicCameraDomain final : public UAcDomain
{
	GENERATED_BODY()
public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** This frame's cinematic pose in the rebased UE world; false when neither a path nor the free camera drives the view. */
	bool GetViewPose(FAcCinematicPose& OutPose) const;
	/** True while a player-anchored follow move is playing (the camera moves with the character). */
	bool IsFollowingPlayer() const;
	/** Load and start the path at the absolute path File. Refused out of world or on a bad file. */
	bool Play(const FString& File, FString& OutError);
	/** Stop a path or the free camera and hand the view back to the follow camera. */
	void Stop();
	/**
	 * Fly the camera from its current pose (WASD, Q/E down/up, right-drag look, wheel speed, Shift fast) while gameplay
	 * input stands aside. Stops a playing path; Play stops it in turn. Refused out of world or before the
	 * Mattekar camera exists.
	 */
	bool StartFreeCamera(FString& OutError);
	void StopFreeCamera();
	/** Start or land the free camera (F8 during Play in the editor). False when it could not start. */
	bool ToggleFreeCamera(FString& OutError);
	/** The free camera drives the view. It draws as the follow camera does, with no lens of its own, unlike a path. */
	bool IsFreeCamera() const { return bFreeCamera; }
	/** The free camera took off from Original View's lens, whose field of view holds the width of the picture. */
	bool UsesOriginalViewLens() const { return bFreeCamera && bFreeOriginalViewLens; }
	/**
	 * Clean feed for capture: 1 hides the HUD panels, nameplates, selection markers, damage numbers and the
	 * cursor; 2 the same but keeps damage numbers; 0 restores everything exactly as it was. Refused out of
	 * world or for another mode. It also ends on bridge loss and on leaving the world.
	 */
	bool SetCleanFeed(int32 Mode, FString& OutError);
	/** True while ac.Cine.CleanFeed 1 or 2 is on; Original View then hides the client's own UI too. */
	bool IsCleanFeedActive() const;
	/** One status line: AC_CINE state=idle|playing|done|free t=.. duration=.. progress=.. clean_feed=N */
	FString DescribeStatus() const;
	/** The current camera as one line of JSON, in the art-bookmark field names plus player_local. */
	bool MakeBookmark(const FString& Label, FString& OutJson, FString& OutError) const;

private:
	friend class FAcCinematicCleanFeedTest;
	friend class FAcFreeCameraPictureTest;

	void StopPath();
	void TickFreeCamera(const FAcFrameContextV2& Ctx, float Dt);
	/** Right button down in free flight: hide the cursor and capture the viewport with raw mouse input. */
	void BeginFreeLook(UWorld& World);
	/** Right button up, or free flight ended: release the capture and the hidden cursor. */
	void EndFreeLook();
	void ReleaseCinematicInput();
	/** Hide the HUD and the cursor once each is reachable (retried every tick while the feed is clean). */
	void ApplyCleanFeedPresentation();
	void RestoreCleanFeed();
	UWorld* GetBridgeWorld() const;

	/**
	 * Seconds into the path. The ONE clock: wall time since Play today. Evaluation is a pure
	 * function of it, so a later phase can swap it for character path progress.
	 */
	double GetElapsedSeconds() const;
	bool ResolvePlayerFrame(const FAcFrameContextV2& Ctx, FTransform& OutFrame) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;

	FAcCinematicPath Path;
	FString PathFile;
	EAcCinematicPlayState State = EAcCinematicPlayState::Idle;
	double ClockStartSeconds = 0.0;
	bool bInWorld = false;
	uint32 PlayerGuid = 0;
	bool bHavePlayerFrame = false;
	FTransform PlayerFrameAbsolute{FTransform::Identity};
	bool bAnchorSampled = false;
	FTransform AnchorAbsolute{FTransform::Identity};
	bool bHaveFollowLocation = false;
	FVector FollowLocationAbsolute{FVector::ZeroVector};
	bool bHaveAbsolutePose = false;
	FAcCinematicPose AbsolutePose;
	bool bHaveViewPose = false;
	FAcCinematicPose ViewPose;

	/** The free camera's pose in absolute world cm (independent of origin rebasing). */
	bool bFreeCamera = false;
	bool bFreeOriginalViewLens = false;
	FAcCinematicPose FreePoseAbsolute;
	/** The mouse wheel's flight-speed scale; kept between flights, as the editor keeps its camera speed. */
	double FreeSpeedScale = 1.0;
	/** A right-drag look holds the viewport's mouse capture (released on the same widget). */
	bool bFreeLooking = false;
	TWeakPtr<SViewport> FreeLookViewport;
	/** The input this domain blocked while flying, released on the same object. */
	TWeakObjectPtr<UAcBridgeInput> BlockedInput;

	/** Clean-feed state and the overrides it restores (defined in the .cpp). */
	TPimplPtr<FAcCinematicCleanFeed> CleanFeed;
};

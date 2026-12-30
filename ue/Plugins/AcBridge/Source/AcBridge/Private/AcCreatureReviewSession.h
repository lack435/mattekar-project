#pragma once

#include "AcCreaturePilotFitSettings.h"
#include "AcCreaturePilotGrip.h"
#include "AcCreatureReviewMaterials.h"
#include "AcCreatureReviewPlayback.h"
#include "AcCreatureReviewSurface.h"
#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class UAcCreaturePilotComponent;
class ACameraActor;
class AActor;
class AHUD;
class APlayerController;
class UGameViewportClient;
class SWidget;
class UWorld;
class UAcBridgeInput;
class UMattekarCursorSubsystem;
class USceneCaptureComponent2D;
class FJsonObject;

struct FAcCreatureReviewView
{
	FString Angle;
	FString Path;
	FString Result = TEXT("pending");
};

struct FAcCreatureReviewEdit
{
	FAcCreaturePilotGrips Grips;
	FAcCreaturePilotFitSettings Fit;
};

/** Single disposable review session. No Local poses are serialized or exported. */
class FAcCreatureReviewSession final : public TSharedFromThis<FAcCreatureReviewSession>
{
public:
	static TSharedRef<FAcCreatureReviewSession> Get();
	FString Control(UWorld& World, const FString& Action, const FString& ObjectId,
		const FString& Property, double Value);
	bool Open(UWorld& World, uint32 ObjectId);
	void Close();
	void ApplyAndClose();
	void Apply();
	void BeginEdit();
	void Undo();
	void Reset();
	void SetBaseline(bool bEnabled);
	void SetFrozen(bool bEnabled);
	bool Playback(const FString& Action, double Value = 0);
	int32 FrameCount() const;
	int32 FrameIndex() const;
	/** Forced retail clips (clip, clip_play, clip_pause, clip_seek, clip_step, clip_speed,
	 *  clip_loop, clip_off): Property names the clip (an id, next or previous), Value the frame,
	 *  step, speed or loop flag. */
	bool ClipControl(const FString& Action, const FString& Property, double Value);
	/** The creature's own Local clips (raw 0x03 ids), listed once per Setup. */
	const TArray<uint32>& GetClips();
	uint32 GetClipId() const { return ClipId; }
	double GetClipFrame() const { return ClipFrame; }
	/** Zero until the selected clip is first posed; remains known while scrubbing. */
	double GetClipFrameCount() const;
	bool IsClipPlaying() const { return bClipPlaying; }
	double GetClipSpeed() const { return ClipSpeed; }
	bool StartCapture(bool bNeutral);
	void CancelCapture();
	bool IsCapturing() const { return bCapturing; }
	void SetSide(int32 Side);
	bool SetValue(const FString& Property, double Value);
	double GetValue(const FString& Property) const;
	void SetCamera(const FString& View);
	void LookCamera(const FVector2D& Delta);
	void FlyCamera(const FVector& Axes, double DeltaSeconds);
	void SetCameraLooking(bool bEnabled);
	bool IsFreeCamera() const { return bFreeCamera; }
	bool SetContrast(const FString& Mode);
	FString GetContrastLegend() const { return ContrastLegend; }
	void SetExposure(double Value);
	bool PickMarker(const FVector& RayOrigin, const FVector& RayDirection);
	void MoveHandle(const FVector& WorldDelta);
	void SetMoveHand(bool bEnabled) { bMoveHand = bEnabled; }
	void SetPointing(bool bEnabled) { bPointing = bEnabled; }
	bool IsPointing() const { return bPointing; }
	bool IsMovingHand() const { return bMoveHand; }
	/** A rigid (non-humanoid) creature has no fitted hands, so grip and arm controls do not apply. */
	bool HasHands() const;
	bool IsFrozen() const { return bFrozen; }
	bool IsBaseline() const { return bBaseline; }
	int32 GetSide() const { return HandSide; }
	/** Also true while waiting for a replacement pilot of the same creature. */
	bool IsOpen() const { return Pilot.IsValid() || bWaitingForPilot; }
	FString GetLabel() const;
	FString GetMessage() const { return Message; }
	FString Status() const;
	/**
	 * The current pose's hands against the Local hands and each held item's grip against the fitted
	 * fist, with the grips.json position that would seat it (#4386; AcCreatureReviewMeasure.cpp).
	 */
	FString Measure() const;
	/** The edited grips and fit as JSON, ready to paste into the payload. */
	FString FormatEdits() const;
	/** Puts FormatEdits on the clipboard. */
	FString CopyEdits();
	bool GetHandle(FTransform& OutFrame) const;
	bool GetHandFrame(FTransform& OutFrame) const;
	bool GetMarker(FVector& OutWorldPosition) const;
	APlayerController* GetController() const;
	UWorld* GetWorld() const;
	TSharedRef<SWidget> BuildWidget();

private:
	friend class FMattekarCursorOriginalViewTest;
	friend class FAcCreatureReviewEditsTest;
	friend class FAcCreatureReviewPlaybackTest;
	friend class FAcCreatureReviewSurfaceTest;
	friend class FAcCreatureReviewRebindTest;
	friend class FAcCreatureReviewFacingTest;
	bool Tick(float DeltaTime);
	/** A live, unfailed pilot of ObjectId in World; a destroyed one lingers until garbage collection. */
	static UAcCreaturePilotComponent* FindLivePilot(const UWorld& World, uint32 ObjectId);
	/**
	 * The pilot can be replaced under an open review (a failed fit is rebuilt, a creature that
	 * leaves and re-enters gets a new one, #3188). Rebinds to the replacement; false once none
	 * has appeared within the grace period.
	 */
	bool FollowPilot(float DeltaTime);
	void BindPilot(UAcCreaturePilotComponent& Replacement);
	/**
	 * The world yaw the bound creature faces, which the front/back/left/right views and the capture are labelled by.
	 * A humanoid reads it from its shoulders; a rigid creature from its mirrored host (#4342), whose facing does not
	 * depend on which way the creature's Local rig was modelled.
	 */
	double GetFacingYaw() const;
	/** Return the bound pilot to its starting values and live presentation, then drop it. */
	void ReleasePilot();
	/** Remember the bound pilot's frozen sample whenever it changes, for BindPilot. */
	void RememberHeldPose();
	void UpdateCamera();
	void UpdateContrast();
	void TickCapture();
	void FinishCapture(const FString& Reason);
	void AddInspectionStatus(FJsonObject& Json) const;
	void AddClipStatus(FJsonObject& Json) const;
	bool IsClipReady(bool bAllowPlayingFrame) const;
	void TickClip(float DeltaTime);
	void PushClip() const;
	void ClearClip();
	uint32 ReviewSetupId() const;
	TArray<uint32> Clips;
	uint32 ClipSetupId = 0;
	uint32 ClipId = 0;
	double ClipFrame = 0;
	double ClipSpeed = 1;
	bool bClipPlaying = false;
	bool bClipLoop = true;
	bool bCapturing = false;
	bool bCaptureNeutral = false;
	bool bCaptureWasFrozen = false;
	bool bCaptureWasPlaying = false;
	int32 CaptureSettleTicks = 0;
	int32 CaptureView = 0;
	FAcCreatureReviewSample CapturePreviousPose;
	TArray<FAcCreatureReviewView> CaptureViews;
	FString CaptureState;
	FString CaptureDirectory;
	FVector CaptureCenter = FVector::ZeroVector;
	double CaptureDistance = 0;
	double CaptureYaw = 0;
	double CaptureExposure = 0;
	TWeakObjectPtr<AActor> CaptureActor;
	TWeakObjectPtr<USceneCaptureComponent2D> CaptureComponent;
	FAcCreatureReviewMaterials ReviewMaterials;
	FString ContrastMode = TEXT("normal");
	FString ContrastLegend;
	bool AttachmentFrame(FTransform& OutFrame, uint32& OutItemId) const;
	TWeakObjectPtr<UAcCreaturePilotComponent> Pilot;
	/** The reviewed creature; it outlives any one pilot instance. */
	uint32 TargetObjectId = 0;
	bool bWaitingForPilot = false;
	double PilotLostSeconds = 0;
	/** The pose the review holds while frozen, carried to a replacement pilot. */
	FAcCreatureReviewSample HeldPose;
	TWeakObjectPtr<UWorld> ReviewWorld;
	TWeakObjectPtr<UAcBridgeInput> InputOwner;
	TWeakObjectPtr<UMattekarCursorSubsystem> CursorOwner;
	bool bSessionActive = false;
	TWeakObjectPtr<APlayerController> Controller;
	TWeakObjectPtr<AActor> PreviousCamera;
	TWeakObjectPtr<AHUD> Hud;
	bool bOriginalShowHud = true;
	TWeakObjectPtr<ACameraActor> Camera;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	TSharedPtr<SWidget> Widget;
	TWeakPtr<SWidget> PreviousFocus;
	FAcCreatureReviewEdit Baseline;
	FAcCreatureReviewEdit Edit;
	TArray<FAcCreatureReviewEdit> UndoStack;
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle WorldCleanup;
	int32 HandSide = 1;
	bool bBaseline = false;
	bool bFrozen = false;
	bool bMoveHand = false;
	bool bPointing = false;
	bool bHaveMarker = false;
	FAcCreatureReviewSurfacePoint MarkerSurface;
	double OriginalExposure = 0;
	double Exposure = 0;
	double CameraYaw = 0;
	double CameraPitch = 10;
	double CameraDistance = 150;
	bool bCameraActive = false;
	bool bFreeCamera = false;
	FVector FreeCameraPosition = FVector::ZeroVector;
	FRotator FreeCameraRotation = FRotator::ZeroRotator;
	double CameraSpeed = 100;
	FString Message;
};

#include "AcCreatureReviewSession.h"
#include "AcCaptureStreaming.h"
#include "AcCreaturePilotComponent.h"
#include "AcObjectMirror.h"
#include "AcLightingController.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Particles/ParticleSystemComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

bool FAcCreatureReviewSession::StartCapture(bool bNeutral)
{
	// A second human click must not clear the set currently being written.
	if (bCapturing) { return false; }
	CaptureViews.Reset();
	CaptureDirectory.Reset();
	CaptureState = TEXT("rejected");
	bCaptureNeutral = bNeutral;
	if (!Pilot.IsValid() || !GetWorld() || Pilot->LastPose.IsEmpty() || !Pilot->IsVisible())
	{ Message = TEXT("Capture requires a visible creature with an accepted pose."); return false; }
	// An explicit freeze or timeline sample is the capture subject, even if the
	// Local clip keeps playing under it.
	if (!Pilot->HasFrozenReviewPose() && !IsClipReady(/*bAllowPlayingFrame=*/true))
	{
		Message = TEXT("The requested clip pose is pending. Wait for the creature to pose before capturing.");
		return false;
	}
	if (Pilot->bReviewEquipmentChanged)
	{ Message = TEXT("Equipment changed since this sample. Return to live before capturing."); return false; }
	bCaptureWasFrozen = bFrozen;
	bCaptureWasPlaying = Pilot->ReviewPlayback.IsPlaying();
	CapturePreviousPose.Pose = Pilot->ReviewFrozenPose;
	CapturePreviousPose.World = Pilot->ReviewFrozenWorld;
	CapturePreviousPose.Attachments = Pilot->ReviewFrozenAttachments;
	if (bCaptureWasPlaying) { Pilot->ReviewPlayback.Seek(Pilot->ReviewPlayback.Index()); }
	if (!bFrozen) { SetFrozen(true); }
	bCapturing = true;
	CaptureState = TEXT("capturing");
	CaptureView = 0;
	CaptureSettleTicks = 2;
	for (const TCHAR* Angle : {TEXT("front"), TEXT("back"), TEXT("left"), TEXT("right"), TEXT("above")})
	{ CaptureViews.Add({Angle, FString(), TEXT("pending")}); }
	CaptureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
		TEXT("CreatureReview"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	if (!IFileManager::Get().MakeDirectory(*CaptureDirectory, true))
	{ FinishCapture(TEXT("failed: cannot create output directory")); return false; }
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	CaptureActor = GetWorld()->SpawnActor<AActor>(Parameters);
	if (!CaptureActor.IsValid()) { FinishCapture(TEXT("failed: capture actor unavailable")); return false; }
	auto* Capture = NewObject<USceneCaptureComponent2D>(CaptureActor.Get(), NAME_None, RF_Transient);
	CaptureActor->SetRootComponent(Capture);
	CaptureActor->AddInstanceComponent(Capture);
	CaptureComponent = Capture;
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	// Registering resets ShowFlags to the class defaults (USceneCaptureComponent::OnRegister): set them after.
	Capture->RegisterComponent();
	// Manual exposure still needs a view state, even for explicitly queued captures.
	Capture->bAlwaysPersistRenderingState = true;
	Capture->CaptureSource = SCS_FinalColorLDR;
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture->FOVAngle = 40;
	Capture->ShowFlags.SetMotionBlur(false);
	Capture->ShowFlags.SetTemporalAA(false);
	Capture->ShowFlags.SetFog(false);
	Capture->ShowFlags.SetAtmosphere(false);
	Capture->ShowFlags.SetVolumetricFog(false);
	Capture->ShowFlags.SetLighting(!bNeutral);
	Capture->ShowFlags.SetPostProcessing(true);
	// Flat material inspection needs a neutral exposure; contrast materials already
	// compensate the world EV, so retain that EV for their capture and main view.
	CaptureExposure = bNeutral && ContrastMode == TEXT("normal") ? 0 :
		UAcLightingController::GetEffectiveExposureEV() + UAcLightingController::GetWeatherExposureOffsetEV();
	auto& Post = Capture->PostProcessSettings;
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = CaptureExposure;
	Post.bOverride_MotionBlurAmount = true;
	Post.MotionBlurAmount = 0;
	Post.bOverride_BloomIntensity = true;
	Post.BloomIntensity = 0;
	auto* Target = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Target->ClearColor = FLinearColor(0.025f, 0.025f, 0.025f, 1);
	Target->InitCustomFormat(1024, 1024, PF_B8G8R8A8, false);
	Capture->TextureTarget = Target;
	Message = TEXT("Capturing five isolated views. Cancel or close restores presentation; camera and world lighting stay intact.");
	return true;
}

void FAcCreatureReviewSession::TickCapture()
{
	if (!bCapturing) { return; }
	if (!Pilot.IsValid() || !Pilot->IsVisible() || Pilot->HasFailed() || !CaptureComponent.IsValid())
	{ FinishCapture(TEXT("failed: subject or renderer unavailable")); return; }
	if (Pilot->bReviewEquipmentChanged)
	{ FinishCapture(TEXT("failed: equipment changed during capture")); return; }
	if (--CaptureSettleTicks > 0) { return; }
	auto* Capture = CaptureComponent.Get();
	if (CaptureView == 0)
	{
		// The pose drawn now, not the authored mesh's grow-only bounds, which cover every pose ever fitted (#4389).
		const FAcRuntimeSkeletalBoundsBasis* Basis = Pilot->GetBoundsBasis();
		FBox Bounds = Basis ? FAcRuntimeSkeletalMesh::MeasureDrawnPose(*Basis, *Pilot) : FBox(ForceInit);
		if (!Bounds.IsValid) { Bounds = Pilot->Bounds.GetBox(); }
		Capture->ShowOnlyComponent(Pilot.Get());
		for (const auto& Attachment : Pilot->ReviewFrozenAttachments)
		{
			AActor* Item = Pilot->Mirror.IsValid() ? Pilot->Mirror->FindMirroredActor(Attachment.ObjectId) : nullptr;
			if (!Item || Item->IsHidden()) { FinishCapture(TEXT("failed: equipped item unavailable")); return; }
			bool bVisible = false;
			TInlineComponentArray<UPrimitiveComponent*> Components(Item);
			for (UPrimitiveComponent* Component : Components)
			{
				if (Component->IsVisible() && !Component->bHiddenInGame)
				{
					Capture->ShowOnlyComponent(Component);
					// An item's effect is shown but does not set the frame: its bounds are metres across (#4389).
					if (!Component->IsA<UFXSystemComponent>())
					{
						Bounds += Component->Bounds.GetBox();
						bVisible = true;
					}
				}
			}
			if (!bVisible) { FinishCapture(TEXT("failed: equipped item has no visible geometry")); return; }
		}
		CaptureCenter = Bounds.GetCenter();
		CaptureDistance = FMath::Max(50.0, Bounds.GetExtent().Length() * 1.15 / FMath::Sin(FMath::DegreesToRadians(20.0)));
		CaptureYaw = GetFacingYaw();
	}
	static const double Angles[] = {0, 180, -90, 90, 0};
	const FVector Eye = CaptureCenter + FRotator(CaptureView == 4 ? 90 : 0, CaptureYaw + Angles[CaptureView], 0).Vector() * CaptureDistance;
	Capture->SetWorldLocationAndRotation(Eye, (CaptureCenter - Eye).Rotation());
	// At full resolution, not the mips the game camera's distance wanted (#4323): waited for before the first view,
	// kept forced for the rest.
	AcStreamInCaptureTextures(*Capture, CaptureView == 0);
	Capture->CaptureScene();
	FImage Image;
	auto& View = CaptureViews[CaptureView];
	const FString Path = FPaths::Combine(CaptureDirectory, View.Angle + TEXT(".png"));
	if (!FImageUtils::GetRenderTargetImage(Capture->TextureTarget, Image) ||
		!FImageUtils::SaveImageByExtension(*Path, Image))
	{ View.Result = TEXT("failed: image readback or write"); FinishCapture(TEXT("failed")); return; }
	View.Path = Path;
	View.Result = TEXT("ok: isolated subject; environment occluders excluded");
	++CaptureView;
	if (CaptureView == CaptureViews.Num()) { FinishCapture(TEXT("complete")); }
}

void FAcCreatureReviewSession::CancelCapture()
{
	if (bCapturing) { FinishCapture(TEXT("cancelled")); }
}

void FAcCreatureReviewSession::FinishCapture(const FString& Reason)
{
	if (!bCapturing) { return; }
	bCapturing = false;
	CaptureState = Reason;
	for (auto& View : CaptureViews) { if (View.Result == TEXT("pending")) { View.Result = Reason == TEXT("complete") ? TEXT("failed") : Reason; } }
	if (CaptureActor.IsValid()) { CaptureActor->Destroy(); }
	CaptureActor.Reset();
	CaptureComponent.Reset();
	// The session keeps the pre-capture freeze even when the pilot is gone, so a replacement
	// pilot resumes it rather than the capture's hold.
	bFrozen = bCaptureWasFrozen;
	HeldPose = MoveTemp(CapturePreviousPose);
	if (Pilot.IsValid())
	{
		Pilot->bReviewFrozen = bFrozen;
		Pilot->ReviewFrozenPose = HeldPose.Pose;
		Pilot->ReviewFrozenWorld = HeldPose.World;
		Pilot->ReviewFrozenAttachments = HeldPose.Attachments;
		Pilot->bReviewDirty = true;
		if (bCaptureWasPlaying) { Pilot->ReviewPlayback.Play(); }
	}
	Message = FString::Printf(TEXT("Capture %s: %s"), *Reason, *CaptureDirectory);
}

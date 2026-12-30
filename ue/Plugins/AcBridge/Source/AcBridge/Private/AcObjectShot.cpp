#include "AcObjectShot.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCaptureBackground.h"
#include "AcCaptureStreaming.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreaturePilotComponent.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Particles/ParticleSystemComponent.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.h"
#include "AcScreenshot.h"
#include "AcUiModel.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Ticker.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"

static bool AcResolveShotObject(const UAcBridgeSubsystem& Bridge, const FAcCoherentPresentationFrameV1& Frame,
	const FString& Text, uint32& OutObjectId, FString& OutError)
{
	OutObjectId = 0;
	if (Text.IsEmpty())
	{
		const UAcUiModel* Ui = Bridge.GetUiModel();
		if (Ui && Ui->GetSelection().bValid && Ui->GetSelection().bHasTarget)
		{
			OutObjectId = static_cast<uint32>(Ui->GetSelection().SelectedIid);
		}
	}
	else if (Text.Equals(TEXT("player"), ESearchCase::IgnoreCase))
	{
		OutObjectId = Frame.PlayerGuid;
	}
	else
	{
		TCHAR* End = nullptr;
		const uint64 Parsed = FCString::Strtoui64(*Text, &End, 0);
		if (End && *End == 0 && Parsed <= MAX_uint32)
		{
			OutObjectId = static_cast<uint32>(Parsed);
		}
	}
	if (OutObjectId == 0)
	{
		OutError = Text.IsEmpty() ? TEXT("select an object or pass its id") : TEXT("invalid object id");
		return false;
	}
	return true;
}

namespace
{
	/** Where a runtime rig's per-bone boxes live: a Classic rig's in the skeletal cache, a Restored
	 *  outfit's with the outfits (the same sources object picking uses). */
	struct FShotBasisSources
	{
		const UAcRuntimeSkeletalCacheDomain* SkeletalCache = nullptr;
		const UAcCharacterPresentationDomain* Characters = nullptr;

		const FAcRuntimeSkeletalBoundsBasis* Find(const USkinnedMeshComponent& Component) const
		{
			if (const UAcCreaturePilotComponent* Pilot = Cast<UAcCreaturePilotComponent>(&Component))
			{
				return Pilot->GetBoundsBasis();
			}
			const USkeletalMesh* Mesh = Cast<USkeletalMesh>(Component.GetSkinnedAsset());
			if (!Mesh) { return nullptr; }
			const FAcRuntimeSkeletalBoundsBasis* Basis = SkeletalCache ? SkeletalCache->FindBoundsBasis(*Mesh) : nullptr;
			return Basis || !Characters ? Basis : Characters->FindRestoredBoundsBasis(*Mesh);
		}
	};
}

// A runtime rig's mesh bounds (and a pilot's) are grow-only: they cover every pose the setup has ever
// played, so culling never clips one, and a creature whose setup has played many clips framed as a
// speck (#4389). Frame by the pose drawn now instead: each bone's vertex box at its current transform.
static FBox AcShotFramingBox(const UPrimitiveComponent& Component, const FShotBasisSources& Sources)
{
	if (const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(&Component))
	{
		if (const FAcRuntimeSkeletalBoundsBasis* Basis = Sources.Find(*Skinned))
		{
			const FBox Posed = FAcRuntimeSkeletalMesh::MeasureDrawnPose(*Basis, *Skinned);
			if (Posed.IsValid) { return Posed; }
		}
	}
	return Component.Bounds.GetBox();
}

// Component joins the shot when it is drawn. A hidden Classic source behind a Remastered overlay is
// skipped, and so is a source another presenter draws in its place (a creature pilot leaves it visible
// but out of the main pass), so the shot shows what the player sees.
static void AcAddShotComponent(UPrimitiveComponent& Component, const FShotBasisSources& Sources,
	TArray<UPrimitiveComponent*>& OutComponents, FBox& OutBounds)
{
	if (Component.IsVisible() && !Component.bHiddenInGame && Component.IsRegistered() && Component.bRenderInMainPass)
	{
		OutComponents.Add(&Component);
		// An effect (a weapon's element glow, a creature's aura) is drawn but does not set the frame: its
		// bounds are padded for its particles' travel, metres across on a staff (#4389).
		if (!Component.IsA<UFXSystemComponent>())
		{
			OutBounds += AcShotFramingBox(Component, Sources);
		}
	}
}

static void AcAddShotActor(AActor& Actor, const FShotBasisSources& Sources, TArray<UPrimitiveComponent*>& OutComponents,
	FBox& OutBounds)
{
	TInlineComponentArray<UPrimitiveComponent*> Components(&Actor);
	for (UPrimitiveComponent* Component : Components)
	{
		AcAddShotComponent(*Component, Sources, OutComponents, OutBounds);
	}
}

// Where a part's joint is drawn now: the origin of its Part<NN> bone on the first drawn rig that has one (the body, a
// Restored outfit, a worn garment or a creature pilot: every runtime rig names its part bones so).
static bool AcFindShotPartJoint(const TArray<UPrimitiveComponent*>& Components, int32 Part, FVector& OutJoint)
{
	const FName Bone(*FString::Printf(TEXT("Part%02d"), Part));
	for (const UPrimitiveComponent* Component : Components)
	{
		if (const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Component))
		{
			const int32 BoneIndex = Skinned->GetBoneIndex(Bone);
			if (BoneIndex != INDEX_NONE)
			{
				OutJoint = Skinned->GetBoneTransform(BoneIndex).GetLocation();
				return true;
			}
		}
	}
	return false;
}

bool AcGatherObjectShotSubject(UWorld& World, uint32 ObjectId, bool bIncludeAttached, FAcObjectShotSubject& Out,
	FString& OutError)
{
	Out = FAcObjectShotSubject();
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcObjectMirror* Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr;
	const UAcPresentationFrameDomain* Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Presentation ? Presentation->GetPresentationFrame() : nullptr;
	if (!Mirror || !Frame.IsValid())
	{
		OutError = TEXT("no live bridge frame in this world");
		return false;
	}
	AActor* Subject = Mirror->FindMirroredActor(ObjectId);
	if (!Subject || Subject->IsHidden())
	{
		OutError = FString::Printf(TEXT("object 0x%08X is not a live mirrored actor"), ObjectId);
		return false;
	}
	const FShotBasisSources Sources{Bridge->GetDomain<UAcRuntimeSkeletalCacheDomain>(),
		Bridge->GetDomain<UAcCharacterPresentationDomain>()};
	AcAddShotActor(*Subject, Sources, Out.Components, Out.Bounds);
	// A creature pilot draws the subject from its own transient host actor (#3180).
	if (UAcCreaturePilotComponent* Pilot = UAcCreaturePilotComponent::FindPresenting(World, ObjectId))
	{
		AcAddShotComponent(*Pilot, Sources, Out.Components, Out.Bounds);
	}
	if (bIncludeAttached)
	{
		for (const FAcObjectAttachmentV1& Attachment : Frame->Attachments)
		{
			AActor* Item = Attachment.ParentId == ObjectId ? Mirror->FindMirroredActor(Attachment.ObjectId) : nullptr;
			if (Item && !Item->IsHidden())
			{
				AcAddShotActor(*Item, Sources, Out.Components, Out.Bounds);
			}
		}
	}
	if (Out.Components.IsEmpty() || !Out.Bounds.IsValid)
	{
		OutError = FString::Printf(TEXT("object 0x%08X draws nothing yet"), ObjectId);
		return false;
	}
	Out.Subject = Subject;
	return true;
}

bool AcGatherActorShotSubject(UWorld& World, AActor& Actor, FAcObjectShotSubject& Out)
{
	Out = FAcObjectShotSubject();
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const FShotBasisSources Sources{Bridge ? Bridge->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr,
		Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr};
	AcAddShotActor(Actor, Sources, Out.Components, Out.Bounds);
	if (Out.Components.IsEmpty() || !Out.Bounds.IsValid)
	{
		return false;
	}
	Out.Subject = &Actor;
	return true;
}

bool FAcObjectShotWait::IsReady(UWorld& World, const FAcObjectShotOptions& Options)
{
	// Reading a payload takes well under a second; a machine short of slots or disk takes longer.
	constexpr double LongestSeconds = 8.0;
	// Renewed every frame of the wait, so it only has to outlast a slow frame: a cancelled shot's lapses by itself.
	constexpr double HoldSeconds = 2.0;
	// The new load is posed and drawn once before its picture.
	constexpr double SettleSeconds = 0.2;
	bStillCoarse = false;
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcPresentationFrameDomain* Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Presentation ? Presentation->GetPresentationFrame() : nullptr;
	uint32 ObjectId = 0;
	FString Error;
	// What cannot be shot is the shot's to say.
	UAcCreaturePilotComponent* Pilot = Options.bFullDetail && Frame.IsValid() &&
		AcResolveShotObject(*Bridge, *Frame, Options.ObjectId, ObjectId, Error) ?
		UAcCreaturePilotComponent::FindPresenting(World, ObjectId) : nullptr;
	if (!Pilot)
	{
		return true;
	}
	const double Now = FPlatformTime::Seconds();
	Pilot->HoldNearPayload(Now + HoldSeconds);
	if (!Pilot->IsFarPayload())
	{
		return Now >= ReadyAtSeconds;
	}
	if (DeadlineSeconds == 0.0)
	{
		DeadlineSeconds = Now + LongestSeconds;
	}
	ReadyAtSeconds = Now + SettleSeconds;
	bStillCoarse = Now >= DeadlineSeconds;
	return bStillCoarse;
}

bool AcRenderObjectShot(UWorld& World, const FAcObjectShotOptions& Options, FImage& OutImage, FString& OutError)
{
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcPresentationFrameDomain* Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Presentation ? Presentation->GetPresentationFrame() : nullptr;
	if (!Frame.IsValid())
	{
		OutError = TEXT("no live bridge frame in this world");
		return false;
	}
	uint32 ObjectId = 0;
	if (!AcResolveShotObject(*Bridge, *Frame, Options.ObjectId, ObjectId, OutError))
	{
		return false;
	}
	FAcObjectShotSubject Shot;
	if (!AcGatherObjectShotSubject(World, ObjectId, Options.bIncludeAttached, Shot, OutError))
	{
		return false;
	}
	AActor* Subject = Shot.Subject;
	const TArray<UPrimitiveComponent*>& Components = Shot.Components;
	const FBox& Bounds = Shot.Bounds;

	// AC objects face their local +Y; the mirror negates Y, so the actor faces its -Y.
	const double FacingYaw = (-Subject->GetActorRightVector()).Rotation().Yaw;
	FVector Center = Bounds.GetCenter();
	double Radius = FMath::Max(5.0, Bounds.GetExtent().Size());
	if (Options.FocusPart != INDEX_NONE)
	{
		if (!AcFindShotPartJoint(Components, Options.FocusPart, Center))
		{
			OutError = FString::Printf(TEXT("object 0x%08X draws no rig with a Part%02d bone"), ObjectId, Options.FocusPart);
			return false;
		}
		Radius = FMath::Clamp(Options.FocusRadius, 2.0, 200.0);
	}
	const double FieldOfView = FMath::Clamp(Options.FieldOfView, 10.0, 90.0);
	const double Distance = Radius / FMath::Sin(FMath::DegreesToRadians(FieldOfView * 0.5)) * 1.05;
	const FVector Eye = Center + FRotator(Options.Pitch, FacingYaw + Options.Yaw, 0.0).Vector() * Distance;

	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AActor* CaptureActor = World.SpawnActor<AActor>(Parameters);
	if (!CaptureActor)
	{
		OutError = TEXT("capture actor unavailable");
		return false;
	}
	USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(CaptureActor, NAME_None, RF_Transient);
	CaptureActor->SetRootComponent(Capture);
	CaptureActor->AddInstanceComponent(Capture);
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	// Registering resets ShowFlags to the class defaults (USceneCaptureComponent::OnRegister): set them after.
	Capture->RegisterComponent();
	Capture->bAlwaysPersistRenderingState = true;
	Capture->FOVAngle = FieldOfView;
	Capture->PrimitiveRenderMode = Options.bIsolated ? ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList
		: ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;
	if (Options.bIsolated)
	{
		for (UPrimitiveComponent* Component : Components)
		{
			Capture->ShowOnlyComponent(Component);
		}
	}
	Capture->ShowFlags.SetMotionBlur(false);
	Capture->ShowFlags.SetTemporalAA(false);
	Capture->ShowFlags.SetFog(!Options.bIsolated);
	Capture->ShowFlags.SetAtmosphere(!Options.bIsolated);
	Capture->ShowFlags.SetVolumetricFog(false);
	FPostProcessSettings& Post = Capture->PostProcessSettings;
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = Options.bNeutral ? 0.0f :
		UAcLightingController::GetEffectiveExposureEV() + UAcLightingController::GetWeatherExposureOffsetEV();
	Post.bOverride_MotionBlurAmount = true;
	Post.MotionBlurAmount = 0;
	Post.bOverride_BloomIntensity = true;
	Post.BloomIntensity = 0;

	// Rendered at twice the output edge and downsampled: the capture has no temporal anti-aliasing.
	const int32 Size = FMath::Clamp(Options.Size, 256, 2048);
	const int32 RenderSize = Size * 2;
	UTextureRenderTarget2D* Color = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Color->InitCustomFormat(RenderSize, RenderSize, PF_B8G8R8A8, false);
	UTextureRenderTarget2D* Background = NewObject<UTextureRenderTarget2D>(Capture, NAME_None, RF_Transient);
	Background->InitCustomFormat(RenderSize, RenderSize, PF_A32B32G32R32F, true);
	Capture->TextureTarget = Color;
	Capture->SetWorldLocationAndRotation(Eye, (Center - Eye).Rotation());

	// Neutral reads base colour, or unlit colour for a translucent subject (#4950).
	Capture->CaptureSource = SCS_FinalColorLDR;
	if (Options.bNeutral)
	{
		AcSetNeutralCaptureSource(*Capture, *Color, Components);
	}
	// The subject at full resolution, not the mips the game camera's distance wanted (#4323).
	AcStreamInCaptureTextures(Components);
	TOptional<FAcCaptureDetailScope> Detail;
	if (Options.bFullDetail)
	{
		Detail.Emplace(Components);
	}
	// The first capture of a fresh view state can come back unexposed; discard one.
	Capture->CaptureScene();
	Capture->CaptureScene();
	FImage Rendered;
	bool bRead = FImageUtils::GetRenderTargetImage(Color, Rendered) && Rendered.Format == ERawImageFormat::BGRA8;
	if (bRead && Options.bIsolated)
	{
		// Everything past the subject's bounding sphere becomes transparent; translucent surfaces stay (#3152).
		bRead = AcCutOutBackground(*Capture, *Background, Distance + Radius, Rendered);
	}
	else if (bRead)
	{
		for (FColor& Pixel : Rendered.AsBGRA8())
		{
			Pixel.A = 255;
		}
	}
	Detail.Reset();
	CaptureActor->Destroy();
	// Hundreds of megabytes: left for the garbage collector, a few shots fill the video memory and the creatures lose
	// their full loads to it.
	Color->ReleaseResource();
	Background->ReleaseResource();
	if (!bRead)
	{
		OutError = TEXT("capture readback failed");
		return false;
	}
	Rendered.ResizeTo(OutImage, Size, Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	return true;
}

FString AcSaveObjectShot(const FImage& Image, const FString& Stem)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ScreenShotDir(), TEXT("ObjectShots")));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory, AcScreenshot::SanitizeFileStem(Stem) + TEXT(".png"));
	return FImageUtils::SaveImageByExtension(*Path, Image) ? Path : FString();
}

void AcComposeObjectShots(const FImage& Left, const FImage& Right, FImage& OutImage)
{
	const int32 Height = FMath::Max(Left.SizeY, Right.SizeY);
	OutImage.Init(Left.SizeX + Right.SizeX, Height, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	TArrayView64<FColor> Out = OutImage.AsBGRA8();
	for (FColor& Pixel : Out)
	{
		Pixel = FColor(0, 0, 0, 0);
	}
	auto Blit = [&Out, &OutImage](const FImage& Source, int32 OffsetX)
	{
		const TArrayView64<const FColor> In = Source.AsBGRA8();
		for (int32 Y = 0; Y < Source.SizeY; ++Y)
		{
			for (int32 X = 0; X < Source.SizeX; ++X)
			{
				Out[static_cast<int64>(Y) * OutImage.SizeX + OffsetX + X] = In[static_cast<int64>(Y) * Source.SizeX + X];
			}
		}
	};
	Blit(Left, 0);
	Blit(Right, Left.SizeX);
}

static FAutoConsoleCommandWithWorldAndArgs ObjectShotCommand(
	TEXT("ac.ObjectShot"),
	TEXT("A framed shot of one live object, written under Saved/Screenshots/ObjectShots. "
		"Args: [object id|player] [yaw] [pitch] [isolated|scene] [world|neutral] [full|play] [part=<N>]; no id uses the selection, "
		"play keeps the level of detail the play camera picked, part frames that part's joint."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World)
		{
			return;
		}
		FAcObjectShotOptions Options;
		int32 Number = 0;
		for (const FString& Arg : Args)
		{
			if (Arg == TEXT("isolated") || Arg == TEXT("scene"))
			{
				Options.bIsolated = Arg == TEXT("isolated");
			}
			else if (Arg == TEXT("world") || Arg == TEXT("neutral"))
			{
				Options.bNeutral = Arg == TEXT("neutral");
			}
			else if (Arg == TEXT("full") || Arg == TEXT("play"))
			{
				Options.bFullDetail = Arg == TEXT("full");
			}
			else if (Options.ObjectId.IsEmpty() && (Arg.StartsWith(TEXT("0x")) || Arg == TEXT("player")))
			{
				Options.ObjectId = Arg;
			}
			else if (Arg.StartsWith(TEXT("part=")))
			{
				Options.FocusPart = FCString::Atoi(*Arg.Mid(5));
			}
			else if (Arg.IsNumeric())
			{
				(Number++ == 0 ? Options.Yaw : Options.Pitch) = FCString::Atod(*Arg);
			}
		}
		TSharedRef<FAcObjectShotWait> Wait = MakeShared<FAcObjectShotWait>();
		auto Shoot = [Options, Wait](UWorld& ShotWorld)
		{
			FImage Image;
			FString Error;
			if (!AcRenderObjectShot(ShotWorld, Options, Image, Error))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("ac.ObjectShot: %s"), *Error);
				return;
			}
			const FString Stem = FString::Printf(TEXT("object_%s_%d_%d"),
				Options.ObjectId.IsEmpty() ? TEXT("selection") : *Options.ObjectId,
				FMath::RoundToInt32(Options.Yaw), FMath::RoundToInt32(Options.Pitch));
			UE_LOG(LogAcBridge, Display, TEXT("ac.ObjectShot: %s%s"), *AcSaveObjectShot(Image, Stem),
				Wait->IsStillCoarse() ? TEXT(" (the creature's full-detail load did not arrive: this is its coarse one)") : TEXT(""));
		};
		if (Wait->IsReady(*World, Options))
		{
			Shoot(*World);
			return;
		}
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Options, Wait, Shoot, WeakWorld = TWeakObjectPtr<UWorld>(World)](float)
		{
			UWorld* ShotWorld = WeakWorld.Get();
			if (ShotWorld && !Wait->IsReady(*ShotWorld, Options))
			{
				return true;
			}
			if (ShotWorld)
			{
				Shoot(*ShotWorld);
			}
			return false;
		}), 0.0f);
	}));

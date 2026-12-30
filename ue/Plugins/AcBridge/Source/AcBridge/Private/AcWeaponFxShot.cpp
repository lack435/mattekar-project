#include "AcWeaponFxShot.h"

#include "AcBridgeSubsystem.h"
#include "AcCaptureStreaming.h"
#include "AcEffectsDomain.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.h"
#include "AcScreenshot.h"
#include "AcWeaponElementDomain.h"
#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"

// Room around the blade for what rises off it (flames, smoke, vapour) when the whole weapon is framed.
static constexpr double AcWeaponFxMarginCm = 25.0;

static uint32 AcParseFxObject(const FAcCoherentPresentationFrameV1& Frame, const FString& Text)
{
	if (Text.IsEmpty() || Text.Equals(TEXT("player"), ESearchCase::IgnoreCase))
	{
		return Frame.PlayerGuid;
	}
	TCHAR* End = nullptr;
	const uint64 Parsed = FCString::Strtoui64(*Text, &End, 0);
	return End && *End == 0 && Parsed <= MAX_uint32 ? static_cast<uint32>(Parsed) : 0u;
}

/** The effect to shoot for ObjectId (an item with an effect, or a wielder of one), and who wields it (0 for none). */
static const UAcWeaponElementDomain::FEffectView* AcFindFxEffect(const FAcCoherentPresentationFrameV1& Frame,
	const TArray<UAcWeaponElementDomain::FEffectView>& Effects, uint32 ObjectId, uint32& OutWielderId)
{
	OutWielderId = 0;
	for (const UAcWeaponElementDomain::FEffectView& Effect : Effects)
	{
		if (Effect.ObjectId == ObjectId && Effect.Component.IsValid())
		{
			for (const FAcObjectAttachmentV1& Attachment : Frame.Attachments)
			{
				if (Attachment.ObjectId == ObjectId)
				{
					OutWielderId = Attachment.ParentId;
				}
			}
			return &Effect;
		}
	}
	for (const FAcObjectAttachmentV1& Attachment : Frame.Attachments)
	{
		if (Attachment.ParentId != ObjectId)
		{
			continue;
		}
		for (const UAcWeaponElementDomain::FEffectView& Effect : Effects)
		{
			if (Effect.ObjectId == Attachment.ObjectId && Effect.Component.IsValid())
			{
				OutWielderId = ObjectId;
				return &Effect;
			}
		}
	}
	return nullptr;
}

/** The meshes Actor draws, in the world: the weapon itself, not the particles or effects attached to it. */
static FBox AcMeshBounds(const AActor& Actor)
{
	FBox Bounds(ForceInit);
	Actor.ForEachComponent<UMeshComponent>(false, [&Bounds](const UMeshComponent* Mesh)
	{
		if (Mesh->IsRegistered() && Mesh->IsVisible())
		{
			Bounds += Mesh->Bounds.GetBox();
		}
	});
	return Bounds;
}

/** Whether an item at LocationId (AC's ParentLocation) is held as a weapon: the right hand, the left (a bow) or the
 *  off-hand weapon slot; not the shield, a belt, a quiver or heraldry. */
static bool AcIsWeaponLocation(uint32 LocationId)
{
	return LocationId == 1 || LocationId == 2 || LocationId == 8;
}

/** The wielded weapon to frame for ObjectId when it has no effect: the item itself when something wields it, else the
 *  longest item ObjectId holds as a weapon. 0 for none; OutWielderId who wields it. */
static uint32 AcFindWieldedItem(const FAcCoherentPresentationFrameV1& Frame, const UAcObjectMirror& Mirror,
	uint32 ObjectId, uint32& OutWielderId)
{
	OutWielderId = 0;
	for (const FAcObjectAttachmentV1& Attachment : Frame.Attachments)
	{
		if (Attachment.ObjectId == ObjectId)
		{
			OutWielderId = Attachment.ParentId;
			return ObjectId;
		}
	}
	uint32 Longest = 0;
	double LongestCm = 0.0;
	for (const FAcObjectAttachmentV1& Attachment : Frame.Attachments)
	{
		const AActor* Item = Attachment.ParentId == ObjectId && AcIsWeaponLocation(Attachment.LocationId)
			? Mirror.FindMirroredActor(Attachment.ObjectId) : nullptr;
		const FBox Bounds = Item ? AcMeshBounds(*Item) : FBox(ForceInit);
		if (Bounds.IsValid && Bounds.GetSize().GetMax() > LongestCm)
		{
			Longest = Attachment.ObjectId;
			LongestCm = Bounds.GetSize().GetMax();
		}
	}
	OutWielderId = Longest ? ObjectId : 0;
	return Longest;
}

bool AcFrameWeaponFx(UWorld& World, const FAcWeaponFxShotOptions& Options, FAcWeaponFxView& OutView, FString& OutError)
{
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcObjectMirror* Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr;
	const UAcWeaponElementDomain* Elements = Bridge ? Bridge->GetDomain<UAcWeaponElementDomain>() : nullptr;
	const UAcPresentationFrameDomain* Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Presentation ? Presentation->GetPresentationFrame() : nullptr;
	if (!Mirror || !Elements || !Frame.IsValid())
	{
		OutError = TEXT("no live bridge frame in this world");
		return false;
	}
	const uint32 ObjectId = AcParseFxObject(*Frame, Options.ObjectId);
	if (ObjectId == 0)
	{
		OutError = TEXT("invalid object id");
		return false;
	}
	const TArray<UAcWeaponElementDomain::FEffectView> Effects = Elements->GetEffectsForTooling();
	uint32 WielderId = 0;
	const UAcWeaponElementDomain::FEffectView* Effect = AcFindFxEffect(*Frame, Effects, ObjectId, WielderId);
	const UNiagaraComponent* Component = Effect ? Effect->Component.Get() : nullptr;
	const uint32 WeaponId = Effect ? Effect->ObjectId : AcFindWieldedItem(*Frame, *Mirror, ObjectId, WielderId);
	const AActor* Weapon = WeaponId ? Mirror->FindMirroredActor(WeaponId) : nullptr;
	const FBox WeaponBounds = Weapon ? AcMeshBounds(*Weapon) : FBox(ForceInit);
	if (!Component && !WeaponBounds.IsValid)
	{
		OutError = FString::Printf(TEXT("no wielded weapon on 0x%08X (wield one with the ac-bridge wield_item tool)"),
			ObjectId);
		return false;
	}
	// The wielder's front, else the weapon's own: AC objects face their local +Y, which the mirror negates.
	const AActor* Wielder = WielderId ? Mirror->FindMirroredActor(WielderId) : nullptr;
	const AActor* Facing = Wielder ? Wielder : Weapon;
	const double FacingYaw = Facing ? (-Facing->GetActorRightVector()).Rotation().Yaw : 0.0;

	FVector Target{FVector::ZeroVector};
	double Radius = 0.0;
	if (Component)
	{
		// The effect's frame is the blade's: origin at its start, +X along it, stretched by the owner's scale.
		const double Length = Effect->BladeLengthCm * Component->GetComponentScale().X;
		Target = Component->GetComponentLocation() +
			Component->GetForwardVector() * (FMath::Clamp(Options.Focus, 0.0, 1.0) * Length);
		Radius = Length * 0.5 + AcWeaponFxMarginCm;
	}
	else
	{
		// No effect to give the blade (so no axis for Focus): the weapon's mesh, whole.
		Target = WeaponBounds.GetCenter();
		Radius = WeaponBounds.GetExtent().Size() + AcWeaponFxMarginCm;
	}
	const FBox WielderBounds = Wielder ? AcMeshBounds(*Wielder) : FBox(ForceInit);
	if (Options.bFrameWielder && WielderBounds.IsValid)
	{
		// The wielder and everywhere the weapon can sweep round it.
		const FBox Reach = WielderBounds + (WeaponBounds.IsValid ? WeaponBounds : FBox(Target, Target));
		Target = WielderBounds.GetCenter();
		Radius = (Reach.GetCenter() - Target).Size() + Reach.GetExtent().Size() + AcWeaponFxMarginCm;
	}
	Radius = FMath::Max(10.0, Radius);
	const double FieldOfView = FMath::Clamp(Options.FieldOfView, 10.0, 90.0);
	const double Distance = Radius / FMath::Sin(FMath::DegreesToRadians(FieldOfView * 0.5)) * 1.05 /
		FMath::Clamp(Options.Zoom, 0.25, 20.0);
	OutView.Eye = Target + FRotator(Options.Pitch, FacingYaw + Options.Yaw, 0.0).Vector() * Distance;
	OutView.Rotation = (Target - OutView.Eye).Rotation();
	OutView.FieldOfView = FieldOfView;
	OutView.WeaponId = WeaponId;
	OutView.WielderId = WielderId;
	OutView.bWieldedByPlayer = WielderId != 0 && WielderId == Frame->PlayerGuid;
	OutView.bRemastered = Component != nullptr;
	// The picture's right is the view's yaw plus 90: wind toward it crosses the frame left to right.
	OutView.AcrossHeading = FRotator::NormalizeAxis(OutView.Rotation.Yaw + 90.0);
	OutView.AcrossHeading = OutView.AcrossHeading < 0.0 ? OutView.AcrossHeading + 360.0 : OutView.AcrossHeading;
	return true;
}

FAcWeaponFxCamera::~FAcWeaponFxCamera()
{
	End();
}

bool FAcWeaponFxCamera::Begin(UWorld& World, const FAcWeaponFxView& View, int32 InSize, FString& OutError)
{
	End();
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AActor* CaptureActor = World.SpawnActor<AActor>(Parameters);
	if (!CaptureActor)
	{
		OutError = TEXT("capture actor unavailable");
		return false;
	}
	USceneCaptureComponent2D* CaptureComponent = NewObject<USceneCaptureComponent2D>(CaptureActor, NAME_None, RF_Transient);
	CaptureActor->SetRootComponent(CaptureComponent);
	CaptureActor->AddInstanceComponent(CaptureComponent);
	CaptureComponent->bCaptureEveryFrame = false;
	CaptureComponent->bCaptureOnMovement = false;
	// Registering resets ShowFlags to the class defaults (USceneCaptureComponent::OnRegister): set them after.
	CaptureComponent->RegisterComponent();
	CaptureComponent->bAlwaysPersistRenderingState = true;
	CaptureComponent->FOVAngle = View.FieldOfView;
	CaptureComponent->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;
	CaptureComponent->ShowFlags.SetMotionBlur(false);
	CaptureComponent->ShowFlags.SetTemporalAA(false);
	CaptureComponent->ShowFlags.SetVolumetricFog(false);
	CaptureComponent->ShowFlags.SetCloud(View.bClouds);
	FPostProcessSettings& Post = CaptureComponent->PostProcessSettings;
	// The game's exposure, fixed for the burst, so frames and variants compare.
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = UAcLightingController::GetEffectiveExposureEV() +
		UAcLightingController::GetWeatherExposureOffsetEV();
	Post.bOverride_MotionBlurAmount = true;
	Post.MotionBlurAmount = 0;

	// Rendered at twice the output edge and downsampled: the capture has no temporal anti-aliasing.
	Size = FMath::Clamp(InSize, 128, 1024);
	UTextureRenderTarget2D* Color = NewObject<UTextureRenderTarget2D>(CaptureComponent, NAME_None, RF_Transient);
	Color->InitCustomFormat(Size * 2, Size * 2, PF_B8G8R8A8, false);
	CaptureComponent->TextureTarget = Color;
	CaptureComponent->CaptureSource = SCS_FinalColorLDR;
	CaptureComponent->SetWorldLocationAndRotation(View.Eye, View.Rotation);
	Actor = CaptureActor;
	SceneCapture = CaptureComponent;
	Target = Color;
	bPrimed = false;
	Subject.Reset();
	// Retail's billboards turn toward one viewer: this camera, while the burst runs, so they read as they would from
	// here rather than edge-on to the follow camera.
	if (UAcEffectsDomain* Domain = UAcEffectsDomain::Find(World))
	{
		Domain->SetParticleViewOverride(CaptureComponent);
		Effects = Domain;
	}
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	if (const UAcObjectMirror* Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr)
	{
		for (const uint32 Id : {View.WeaponId, View.WielderId})
		{
			if (AActor* Shown = Id ? Mirror->FindMirroredActor(Id) : nullptr)
			{
				Shown->ForEachComponent<UPrimitiveComponent>(false, [this](UPrimitiveComponent* Component)
				{
					Subject.Add(Component);
				});
			}
		}
	}
	return true;
}

bool FAcWeaponFxCamera::Capture(FImage& OutImage, FString& OutError)
{
	USceneCaptureComponent2D* CaptureComponent = SceneCapture.Get();
	UTextureRenderTarget2D* Color = Target.Get();
	if (!CaptureComponent || !Color)
	{
		OutError = TEXT("the capture went away");
		return false;
	}
	TArray<UPrimitiveComponent*> Shown;
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Subject)
	{
		if (UPrimitiveComponent* Live = Component.Get())
		{
			Shown.Add(Live);
		}
	}
	// At full resolution, not the mips the game camera's distance wanted (#4323): waited for before the burst's
	// first frame, kept forced for the rest.
	AcStreamInCaptureTextures(Shown, !bPrimed);
	const FAcCaptureDetailScope Detail(Shown);
	if (!bPrimed)
	{
		// The first capture of a fresh view state can come back unexposed; discard one. It can also be the first draw
		// of a material (the night sky's, the first night of a session: #4828), drawn with a stand-in while its shaders
		// compile, so wait for what it asked for.
		CaptureComponent->CaptureScene();
		FlushRenderingCommands();
		if (GShaderCompilingManager)
		{
			GShaderCompilingManager->FinishAllCompilation();
		}
		bPrimed = true;
	}
	CaptureComponent->CaptureScene();
	FImage Rendered;
	if (!FImageUtils::GetRenderTargetImage(Color, Rendered) || Rendered.Format != ERawImageFormat::BGRA8)
	{
		OutError = TEXT("capture readback failed");
		return false;
	}
	for (FColor& Pixel : Rendered.AsBGRA8())
	{
		Pixel.A = 255;
	}
	Rendered.ResizeTo(OutImage, Size, Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	return true;
}

void FAcWeaponFxCamera::End()
{
	if (UAcEffectsDomain* Domain = Effects.Get())
	{
		Domain->SetParticleViewOverride(nullptr);
	}
	Effects.Reset();
	if (AActor* CaptureActor = Actor.Get())
	{
		CaptureActor->Destroy();
	}
	Actor.Reset();
	SceneCapture.Reset();
	Target.Reset();
}

FString AcSaveWeaponFxShot(const FImage& Image, const FString& Stem)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("WeaponFx")));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory, AcScreenshot::SanitizeFileStem(Stem) + TEXT(".png"));
	return FImageUtils::SaveImageByExtension(*Path, Image) ? Path : FString();
}

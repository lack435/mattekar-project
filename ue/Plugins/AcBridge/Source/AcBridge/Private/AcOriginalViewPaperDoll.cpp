#include "AcOriginalViewPaperDoll.h"

#include "AcFrameContext.h"
#include "AcOriginalViewIndoor.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewScene.h"
#include "AcOriginalViewSceneDraws.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPaperDollPortrait.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Algo/StableSort.h"
#include "Async/Async.h"
#include "Containers/Map.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Math/Box.h"
#include "Math/InverseRotationMatrix.h"
#include "Math/PerspectiveMatrix.h"
#include "Math/TranslationMatrix.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "Util/AcFrameMath.h"

// gmPaperDollUI's figure and CreatureMode's view (re/wire/ui-paperdoll.md).
static constexpr double GAcDollHeadingDegrees = 191.3679;
static constexpr double GAcDollHalfFieldOfViewRadians = UE_DOUBLE_PI / 8.0;
static constexpr double GAcDollNearMeters = 0.1;
static constexpr float GAcDollLightIntensity = 2.0f;
// The ambient 0.3 grey as the device takes it, through a byte.
static constexpr float GAcDollAmbient = 77.0f / 255.0f;
// A submission the render thread has not drawn yet.
static constexpr uint32 GAcDollSubmissionInFlight = MAX_uint32;

struct AcOriginalView::FPaperDoll::FExaminePose
{
	uint32 ActorId = 0;
	FIntPoint PresentedSize{FIntPoint::ZeroValue};
	TArray<FVertex> Vertices;
	TArray<FDraw> Draws;
	FFrameTexturePins Textures;
#if WITH_DEV_AUTOMATION_TESTS
	TArray<FString> UnexpectedAssets;
	TArray<FString> MeshArchives;
#endif
};

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
	struct FPaperDollAssetSources
	{
		TArray<FString> UnexpectedAssets;
		TArray<FString> MeshArchives;
	};
}

// The hosted surfaces can retain a texture while the producer prepares a different figure.
static TMap<TWeakObjectPtr<const UTextureRenderTarget2D>, FPaperDollAssetSources> PaperDollAssetSources;

void AcOriginalView::FPaperDoll::RecordAssetSources(const UTextureRenderTarget2D& Figure, const FFrame& Frame)
{
	for (auto It = PaperDollAssetSources.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	PaperDollAssetSources.Add(TWeakObjectPtr<const UTextureRenderTarget2D>(&Figure),
		FPaperDollAssetSources{Frame.UnexpectedAssets, Frame.MeshArchives});
}

void AcOriginalView::AppendUnexpectedPaperDollAssets(const UTextureRenderTarget2D* Figure, const TCHAR* Owner,
	TArray<FString>& OutAssets)
{
	if (!Figure)
	{
		return;
	}
	const TWeakObjectPtr<const UTextureRenderTarget2D> Key(Figure);
	const FPaperDollAssetSources* Sources = PaperDollAssetSources.Find(Key);
	if (!Sources)
	{
		OutAssets.AddUnique(FString::Printf(TEXT("%s: figure has no submitted mesh sources"), Owner));
		return;
	}
	TArray<FString> Unexpected;
	AcOriginalViewScenePrivate::AppendUnexpectedFrameAssets(Sources->UnexpectedAssets, Sources->MeshArchives, Unexpected);
	for (const FString& Source : Unexpected)
	{
		OutAssets.AddUnique(FString::Printf(TEXT("%s: %s"), Owner, *Source));
	}
}
#endif

AcOriginalView::FPaperDoll::FPaperDoll() = default;
AcOriginalView::FPaperDoll::~FPaperDoll() = default;

static FVector AcToUeVector(const FVector& Ac)
{
	return FVector(Ac.X, -Ac.Y, Ac.Z);
}

static FQuat AcToUeRotation(const FQuat& Ac)
{
	return FQuat(Ac.X, -Ac.Y, Ac.Z, -Ac.W);
}

static AcOriginalView::FFrame MakePaperDollFrame(const FIntPoint& Size)
{
	// The doll's camera looks along AC +Y with +Z up; its projection has a 45 degree vertical field of view over the
	// element's own aspect, near 0.1 m, and D3D9's pixel-centre offset.
	AcOriginalView::FFrame Frame;
	Frame.Size = Size;
	const FMatrix CameraToView = FInverseRotationMatrix(FRotator(0.0, -90.0, 0.0)) * FMatrix(
		FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
	const double Near = GAcDollNearMeters * AcUtil::AcToUe;
	const FReversedZPerspectiveMatrix Projection(GAcDollHalfFieldOfViewRadians, GAcDollHalfFieldOfViewRadians,
		static_cast<double>(Size.Y) / Size.X, 1.0, Near, Near);
	const FTranslationMatrix PixelCenterOffset(FVector(1.0 / Size.X, -1.0 / Size.Y, 0.0));
	Frame.ViewProjection = FMatrix44f(CameraToView * Projection * PixelCenterOffset);
	// One white directional light at intensity 2 travelling along AC (0.3, 1.9, 0.65); the shader takes the
	// direction toward the light. No world light, a 0.3 grey ambient, no fog.
	const FVector Travel = FVector(0.3, 1.9, 0.65).GetSafeNormal();
	Frame.LightDirection = FVector3f(AcToUeVector(-Travel));
	Frame.LightColor = FVector3f(GAcDollLightIntensity);
	Frame.ObjectAmbient = Frame.TerrainAmbient = FVector3f(GAcDollAmbient);
	// Sharp mode biases mips by -1.4 only below the anisotropic filtering preference; the raster samples as that
	// preference does (re/wire/original-view-rendering.md), where the doll keeps the world's bias.
	return Frame;
}

UTextureRenderTarget2D* AcOriginalView::FPaperDoll::FindReadyInventoryTarget(const FIntPoint& Size) const
{
	return Target.IsValid() && Target.Get() == SubmittedInventoryTarget.Get() && Target->SizeX == Size.X &&
		Target->SizeY == Size.Y && InventoryTargetFence.IsFenceComplete() ? Target.Get() : nullptr;
}

UTextureRenderTarget2D* AcOriginalView::FPaperDoll::UpdateInventory(const FAcFrameContextV2& Context,
	UAcRuntimeContentCacheDomain& WorldCache, const FAcOriginalViewDollPose& Pose, const FIntPoint& Size,
	uint32 FlashRegions, bool bBrightFlash, bool bPrewarmOnly)
{
	UTextureRenderTarget2D* Ready = FindReadyInventoryTarget(Size);
	if (bPrewarmOnly && Ready && !bInventoryFrameFlashed && !DrewUnboundTextures())
	{
		return Ready;
	}
	PartDraws = Pending = Missing = 0;
	const FAcAnimatedObjectPresentationFrameV1* Player = Context.Frame
		? Context.PresentationFrame().FindObject(Context.PlayerGuid) : nullptr;
	if (!Player || Size.X <= 0 || Size.Y <= 0 || Pose.Parts.IsEmpty())
	{
		return Ready;
	}
	Entities.Prepare(Context, FVector::ZeroVector, FVector::ForwardVector, FRoomViews{}, Context.PlayerGuid);
	FFrame Frame = MakePaperDollFrame(Size);
	// Keep the live window art in Slate so neither an unfinished render nor a redress can cover its equipment.
	Frame.bCaptureCoverage = true;
	const FVector Camera = AcToUeVector(Pose.Camera) * AcUtil::AcToUe;

	// Each part stands where the held frame puts it in the figure's frame, scaled by the player's scale and turned
	// to the doll's heading at the origin (CPartArray_UpdateParts); its appearance is the player's own.
	const float Scale = Player->Object.scale > 0.0f && FMath::IsFinite(Player->Object.scale) ? Player->Object.scale : 1.0f;
	const FQuat Heading(FVector::UpVector, FMath::DegreesToRadians(-GAcDollHeadingDegrees));
	FFrameTexturePins TexturePins;
	for (const FEntityDraw& Draw : Entities.GetDraws())
	{
		if (Draw.Part->object_id != Context.PlayerGuid || Draw.Part->part_index >= static_cast<uint32>(Pose.Parts.Num()))
		{
			continue;
		}
		const FAcOriginalViewDollPose::FPart& Held = Pose.Parts[Draw.Part->part_index];
		FEntityDraw Posed = Draw;
		Posed.Transform = FTransform(AcToUeRotation(Heading * Held.Rotation),
			AcToUeVector(Heading.RotateVector(Held.Origin * Scale)) * AcUtil::AcToUe, Draw.Transform.GetScale3D());
		AcOriginalViewEntityPart LitPart{};
		if (FlashRegions != 0u && (FlashRegions == AcPaperDollPortrait::WholeFigure ||
			(FlashRegions & AcPaperDollPortrait::RegionOfPart(static_cast<int32>(Draw.Part->part_index))) != 0u))
		{
			LitPart = *Draw.Part;
			LitPart.luminosity = bBrightFlash ? 0.99f : 0.0f;
			LitPart.diffuse = bBrightFlash ? 1.0f : 0.35f;
			Posed.Part = &LitPart;
		}
		const int32 VerticesBeforePart = Frame.Vertices.Num();
		AppendEntityPart(Entities, WorldCache, Posed, Camera, TexturePins, Frame, Pending, Missing);
		if (Frame.Vertices.Num() > VerticesBeforePart)
		{
			++PartDraws;
		}
	}
	if (PartDraws != 0 && Pending == 0 && Missing == 0 && Submit(MoveTemp(Frame), MoveTemp(TexturePins)))
	{
		bInventoryFrameFlashed = FlashRegions != 0u;
		if (SubmittedInventoryTarget.Get() != Target.Get())
		{
			SubmittedInventoryTarget = Target.Get();
			InventoryTargetFence.BeginFence();
		}
	}
	return FindReadyInventoryTarget(Size);
}

static void FrameExamineFigure(AcOriginalView::FFrame& Frame)
{
	FBox3f Bounds(ForceInit);
	Bounds += FVector3f::ZeroVector;
	for (const AcOriginalView::FVertex& Vertex : Frame.Vertices)
	{
		Bounds += Vertex.CameraRelativePosition;
	}
	FVector3f Camera = Bounds.GetCenter();
	// Retail fits the height from the near edge of the clone's box. UE space reverses the AC Y axis.
	const float HalfHeight = Bounds.GetExtent().Z;
	const float Vertical = static_cast<float>(FMath::Tan(GAcDollHalfFieldOfViewRadians));
	const float Near = static_cast<float>(GAcDollNearMeters * AcUtil::AcToUe);
	Camera.Y = Bounds.Max.Y + FMath::Max(Near, HalfHeight / Vertical);
	for (AcOriginalView::FVertex& Vertex : Frame.Vertices)
	{
		Vertex.CameraRelativePosition -= Camera;
	}
}

bool AcOriginalView::FPaperDoll::UpdateExamine(const FAcFrameContextV2& Context, UAcRuntimeContentCacheDomain& WorldCache,
	uint32 ActorId, const FIntPoint& Size)
{
	if (Size.X <= 0 || Size.Y <= 0)
	{
		return false;
	}
	if (ExaminePose && ExaminePose->ActorId == ActorId)
	{
		return PresentExaminePose(Size);
	}
	ExaminePose.Reset();
	PartDraws = Pending = Missing = 0;
	if (!Context.Frame || !Context.World)
	{
		return false;
	}
	const FAcCoherentPresentationFrameV1& World = Context.PresentationFrame();
	if (!World.FindObject(ActorId))
	{
		return false;
	}
	Entities.Prepare(Context, FVector::ZeroVector, FVector::ForwardVector, FRoomViews{}, ActorId);
	FTransform Root = FTransform::Identity;
	if (!Entities.FindRootTransform(ActorId, Context.World->OriginLocation, Root))
	{
		return false;
	}
	FFrame Frame;
	FFrameTexturePins TexturePins;
	const FQuat Heading(FVector::UpVector, UE_DOUBLE_PI);
	bool bActorDrawn = false;
	for (const FEntityDraw& Draw : Entities.GetDraws())
	{
		FEntityDraw Posed = Draw;
		Posed.Transform = Draw.Transform.GetRelativeTransform(Root);
		Posed.Transform.SetRotation(Heading * Posed.Transform.GetRotation());
		Posed.Transform.SetLocation(Heading.RotateVector(Posed.Transform.GetLocation()));
		const int32 Before = Frame.Vertices.Num();
		AppendEntityPart(Entities, WorldCache, Posed, FVector::ZeroVector, TexturePins, Frame, Pending, Missing);
		if (Frame.Vertices.Num() > Before)
		{
			++PartDraws;
			bActorDrawn |= Draw.Part->object_id == ActorId;
		}
	}
	if (!bActorDrawn || Pending > 0)
	{
		return false;
	}
	ExaminePose = MakeUnique<FExaminePose>();
	ExaminePose->ActorId = ActorId;
	ExaminePose->Vertices = MoveTemp(Frame.Vertices);
	ExaminePose->Draws = MoveTemp(Frame.Draws);
	ExaminePose->Textures = MoveTemp(TexturePins);
#if WITH_DEV_AUTOMATION_TESTS
	ExaminePose->UnexpectedAssets = MoveTemp(Frame.UnexpectedAssets);
	ExaminePose->MeshArchives = MoveTemp(Frame.MeshArchives);
#endif
	return PresentExaminePose(Size);
}

bool AcOriginalView::FPaperDoll::PresentExaminePose(const FIntPoint& Size)
{
	// The pose draws once; a part whose texture the RHI had not bound yet drew black, so draw it again (#6642).
	if (ExaminePose->PresentedSize == Size && Target.IsValid() && !DrewUnboundTextures())
	{
		return true;
	}
	FFrame Frame = MakePaperDollFrame(Size);
	Frame.bCaptureCoverage = true;
	Frame.Vertices = ExaminePose->Vertices;
	Frame.Draws = ExaminePose->Draws;
#if WITH_DEV_AUTOMATION_TESTS
	Frame.UnexpectedAssets = ExaminePose->UnexpectedAssets;
	Frame.MeshArchives = ExaminePose->MeshArchives;
#endif
	FrameExamineFigure(Frame);
	FFrameTexturePins Textures = ExaminePose->Textures;
	if (!Submit(MoveTemp(Frame), MoveTemp(Textures)))
	{
		return false;
	}
	ExaminePose->PresentedSize = Size;
	return true;
}

bool AcOriginalView::FPaperDoll::Submit(FFrame&& Frame, FFrameTexturePins&& TexturePins)
{
	// Opaque parts first, the alpha list after (retail flushes it at the end of the doll draw).
	Algo::StableSortBy(Frame.Draws, &FDraw::DeferredQueue);

	const FIntPoint Size = Frame.Size;
	if (!Target.IsValid() || Target->SizeX != Size.X || Target->SizeY != Size.Y)
	{
		Target.Reset(NewObject<UTextureRenderTarget2D>());
		Target->bForceLinearGamma = true;
		Target->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, true);
		// Consume the deferred initialization before the figure draw can be erased by its clear.
		Target->UpdateResourceImmediate(false);
	}
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	if (!Resource)
	{
		return false;
	}
#if WITH_DEV_AUTOMATION_TESTS
	RecordAssetSources(*Target, Frame);
#endif
	// Each submission reports into its own count, so a late draw of an older one cannot clear a newer one's.
	SubmittedUnboundTextures = MakeShared<std::atomic<uint32>, ESPMode::ThreadSafe>(GAcDollSubmissionInFlight);
	ENQUEUE_RENDER_COMMAND(AcOriginalViewPaperDoll)(
		[Resource, Frame = MoveTemp(Frame), Textures = MoveTemp(TexturePins), Unbound = SubmittedUnboundTextures,
			HeldTarget = TStrongObjectPtr<UTextureRenderTarget2D>(Target.Get())](FRHICommandListImmediate& Commands) mutable
		{
			Unbound->store(Draw(Commands, Resource->GetRenderTargetTexture(), Frame));
			// TextureReference is embedded in its UObject. Keep it through submission.
			AsyncTask(ENamedThreads::GameThread, [Textures = MoveTemp(Textures), Target = MoveTemp(HeldTarget)]() mutable
			{
				Textures.Pins.Reset();
				Target.Reset();
			});
		});
	return true;
}

bool AcOriginalView::FPaperDoll::DrewUnboundTextures() const
{
	if (!SubmittedUnboundTextures)
	{
		return false;
	}
	const uint32 Unbound = SubmittedUnboundTextures->load();
	return Unbound != GAcDollSubmissionInFlight && Unbound != 0;
}

FString AcOriginalView::FPaperDoll::Describe() const
{
	return FString::Printf(TEXT("doll_parts=%u doll_pending=%u doll_missing=%u"), PartDraws, Pending, Missing);
}

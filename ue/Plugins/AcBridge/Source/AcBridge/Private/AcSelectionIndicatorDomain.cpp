#include "AcSelectionIndicatorDomain.h"
#include "AcUiZBands.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcCore/AcUiArt.h"
#include "AcFrameContext.h"
#include "AcGamepadUseHintDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcObjectMirror.h"
#include "AcOriginalViewProjection.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcSelectionIndicatorLayout.h"
#include "AcUiPresentation.h"
#include "Util/AcFrameMath.h"

#include "Camera/PlayerCameraManager.h"
#include "Containers/ArrayView.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "SceneView.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

static TAutoConsoleVariable<int32> CVarSelectionIndicator(
	TEXT("ac.SelectionIndicator"), 1,
	TEXT("Show the selection markers around the selected object (and the screen-edge arrow ")
	TEXT("when it is off-screen) while the retail Vivid Targeting Indicator option is on. 0 disables them."),
	ECVF_Default);

// Remastered uses Slate units. Original View uses the retail art's physical pixel dimensions.
static const FVector2f GCornerMarkerSize(12.0f, 12.0f); // layout box each corner marker occupies
// Width across the base, length base-to-apex. Narrower than long so the apex reads clearly.
static const FVector2f GCornerMarkerShape(9.0f, 12.0f);
static const FVector2f GArrowSize(16.0f, 22.0f);
static constexpr float GScreenMargin = 8.0f;     // retail keeps every marker 8 px inside the edge
// Retail's GameViewport overlays: the markers sit just under the Decal overlay composite and
// every UMG panel (AcUiZBands.h).
static constexpr int32 GOverlayZOrder = AcUiZBands::SelectionIndicator;
static constexpr uint32 RetailIndicatorArtCategory = 0x10000009;
static constexpr uint32 RetailIndicatorArtCount = 12;
static const FVector2f RetailOffscreenSize(24.0f, 24.0f);

static FLinearColor AcScaleRgb(const FLinearColor& Color, float Scale)
{
	return FLinearColor(Color.R * Scale, Color.G * Scale, Color.B * Scale, Color.A);
}

static FLinearColor AcTowardWhite(const FLinearColor& Color, float Amount)
{
	FLinearColor Lit = FMath::Lerp(Color, FLinearColor::White, Amount);
	Lit.A = Color.A;
	return Lit;
}

/**
 * Appends one Remastered faceted three-sided pyramid seen from above, pointing
 * along Direction from Center: a lit face, a mid face, and a shaded base face meeting at an
 * inner peak.
 */
static void AcAppendPyramid(TArray<FSlateVertex>& Vertices, TArray<SlateIndex>& Indices,
	TArray<FVector2f>& Outline, const FSlateRenderTransform& Transform, const FVector2f& Center,
	const FVector2f& Direction, float Length, float Width, const FLinearColor& Color)
{
	const FVector2f Across(Direction.Y, -Direction.X);
	const FVector2f Apex = Center + Direction * (Length * 0.5f);
	const FVector2f BaseMid = Center - Direction * (Length * 0.5f);
	const FVector2f BaseLeft = BaseMid + Across * (Width * 0.5f);
	const FVector2f BaseRight = BaseMid - Across * (Width * 0.5f);
	const FVector2f Peak = Center - Direction * (Length * 0.12f);

	const FVector2f Faces[3][3] = {
		{ Apex, BaseLeft, Peak },
		{ Apex, Peak, BaseRight },
		{ BaseLeft, BaseRight, Peak },
	};
	const FLinearColor FaceColors[3] = {
		AcTowardWhite(Color, 0.15f),
		AcScaleRgb(Color, 0.7f),
		AcScaleRgb(Color, 0.4f),
	};
	for (int32 Face = 0; Face < 3; ++Face)
	{
		const FColor Packed = FaceColors[Face].ToFColor(true);
		for (const FVector2f& Point : Faces[Face])
		{
			Indices.Add(static_cast<SlateIndex>(Vertices.Num()));
			Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(
				Transform, Point, FVector2f::ZeroVector, Packed));
		}
	}
	Outline = { Apex, BaseLeft, BaseRight, Apex };
}

/** Four corner brackets on Box: a dark line under a bright one, so they stand out from any ground and from the pyramids. */
static void AcPaintLockBrackets(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer, const FBox2f& Box,
	const FLinearColor& Color)
{
	const FVector2f Size = Box.GetSize();
	const float Arm = FMath::Clamp(FMath::Min(Size.X, Size.Y) * 0.25f, 9.0f, 24.0f);
	for (const FVector2f& Corner : {Box.Min, FVector2f(Box.Max.X, Box.Min.Y), Box.Max, FVector2f(Box.Min.X, Box.Max.Y)})
	{
		const FVector2f Inward(Corner.X == Box.Min.X ? Arm : -Arm, Corner.Y == Box.Min.Y ? Arm : -Arm);
		const TArray<FVector2f> Line{Corner + FVector2f(Inward.X, 0.0f), Corner, Corner + FVector2f(0.0f, Inward.Y)};
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Line, ESlateDrawEffect::None,
			FLinearColor(0.0f, 0.0f, 0.0f, 0.85f * Color.A), true, 6.5f);
		FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(), Line, ESlateDrawEffect::None, Color,
			true, 3.0f);
	}
}

/** What the use button would use (#10023), quieter than any selection. */
static void AcPaintUseMark(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
	const FAcSelectionIndicatorPlacement& Placement)
{
	const float Opacity = Placement.Color.A * (AcUiPresentation::IsHighContrast() ? 1.0f : 0.75f);
	const FBox2f Box = AcSelectionIndicatorLayout::PlaceLockBrackets(Placement.Corners, GCornerMarkerSize, 0.0f);
	const FVector2f Size = Box.GetSize();
	const float Arm = FMath::Clamp(FMath::Min(Size.X, Size.Y) * 0.2f, 7.0f, 16.0f);
	for (const FVector2f& Corner : {Box.Min, FVector2f(Box.Max.X, Box.Min.Y), Box.Max, FVector2f(Box.Min.X, Box.Max.Y)})
	{
		const FVector2f Inward(Corner.X == Box.Min.X ? Arm : -Arm, Corner.Y == Box.Min.Y ? Arm : -Arm);
		const TArray<FVector2f> Line{Corner + FVector2f(Inward.X, 0.0f), Corner, Corner + FVector2f(0.0f, Inward.Y)};
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Line, ESlateDrawEffect::None,
			FLinearColor(0.0f, 0.0f, 0.0f, 0.6f * Opacity), true, 4.0f);
		FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(), Line, ESlateDrawEffect::None,
			FLinearColor(1.0f, 1.0f, 1.0f, FMath::Min(Opacity * 1.4f, 1.0f)), true, 1.75f);
	}
}

class SAcSelectionIndicator : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcSelectionIndicator) {}
		SLATE_ARGUMENT(TWeakObjectPtr<const UAcSelectionIndicatorDomain>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Initialize(Args._Owner, false);
	}

protected:
	void Initialize(TWeakObjectPtr<const UAcSelectionIndicatorDomain> InOwner, bool bUseRetailArt)
	{
		Owner = InOwner;
		bRetail = bUseRetailArt;
		SetVisibility(EVisibility::HitTestInvisible);
		ForceVolatile(true); // the target and camera move every frame; never cache the paint
	}

public:
	void UpdateRetailTint(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance, const FLinearColor& RadarColor)
	{
		if (RetailAppearance.Pin() != Appearance)
		{
			RetailAppearance = Appearance;
			RetailTint.Reset();
			for (uint32 Index = 0; Index < RetailIndicatorArtCount; ++Index)
			{
				RetailBrushes[Index] = FSlateBrush{};
				RetailTextures[Index].Reset();
			}
		}
		const FLinearColor Tint(RadarColor.R, RadarColor.G, RadarColor.B, 1.0f);
		if (!Appearance || (RetailTint.IsSet() && RetailTint.GetValue() == Tint))
		{
			return;
		}
		RetailTint = Tint;
		for (uint32 Index = 0; Index < RetailIndicatorArtCount; ++Index)
		{
			UpdateRetailTexture(*Appearance, Index, Tint);
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UAcSelectionIndicatorDomain* Domain = Owner.Get();
		FAcSelectionIndicatorPlacement Placement;
		if (FAcSelectionIndicatorPlacement UseMark; Domain && !bRetail && FSlateApplication::IsInitialized() &&
			Domain->ResolveUseMark(UE::Slate::CastToVector2f(AllottedGeometry.GetLocalSize()), UseMark))
		{
			UseMark.Color.A *= InWidgetStyle.GetColorAndOpacityTint().A;
			AcPaintUseMark(AllottedGeometry, OutDrawElements, LayerId, UseMark);
			LayerId += 2;
		}
		if (Domain == nullptr || !FSlateApplication::IsInitialized() ||
			!Domain->ResolvePlacement(UE::Slate::CastToVector2f(AllottedGeometry.GetLocalSize()), bRetail, Placement))
		{
			return LayerId;
		}
		if (bRetail)
		{
			return PaintRetail(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle, Placement);
		}

		const FSlateRenderTransform& Transform = AllottedGeometry.GetAccumulatedRenderTransform();
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;
		TArray<TArray<FVector2f>> Outlines;
		FLinearColor Color = Placement.Color;
		Color.A *= InWidgetStyle.GetColorAndOpacityTint().A;
		if (Placement.bOnScreen && Placement.LockedOn > 0.0f)
		{
			AcPaintLockBrackets(AllottedGeometry, OutDrawElements, LayerId + 2,
				AcSelectionIndicatorLayout::PlaceLockBrackets(Placement.Corners, GCornerMarkerSize, Placement.LockedOn),
				Color.CopyWithNewOpacity(Color.A * Placement.LockedOn));
			Color.A *= 1.0f - Placement.LockedOn;
		}
		if (Placement.bOnScreen)
		{
			const FVector2f Half = GCornerMarkerSize * 0.5f;
			const FVector2f TopLeft[4] = { Placement.Corners.TopLeft, Placement.Corners.TopRight,
				Placement.Corners.BottomLeft, Placement.Corners.BottomRight };
			FVector2f Directions[4];
			AcSelectionIndicatorLayout::PointCornersInward(Placement.Corners, GCornerMarkerSize, Directions);
			for (int32 Index = 0; Index < 4; ++Index)
			{
				AcAppendPyramid(Vertices, Indices, Outlines.AddDefaulted_GetRef(), Transform,
					TopLeft[Index] + Half, Directions[Index], GCornerMarkerShape.Y, GCornerMarkerShape.X,
					Color);
			}
		}
		else
		{
			const float Radians = FMath::DegreesToRadians(Placement.ArrowAngleDegrees);
			AcAppendPyramid(Vertices, Indices, Outlines.AddDefaulted_GetRef(), Transform,
				Placement.ArrowCenter, FVector2f(FMath::Sin(Radians), -FMath::Cos(Radians)),
				GArrowSize.Y, GArrowSize.X, Color);
		}

		const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
		const FSlateResourceHandle Handle =
			FSlateApplication::Get().GetRenderer()->GetResourceHandle(*White);
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Vertices, Indices,
			nullptr, 0, 0);
		// A thin dark rim keeps pale markers readable against sky, snow, and bright walls.
		const FLinearColor Rim(0.0f, 0.0f, 0.0f, 0.55f * Color.A);
		for (TArray<FVector2f>& Outline : Outlines)
		{
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
				AllottedGeometry.ToPaintGeometry(), MoveTemp(Outline), ESlateDrawEffect::None, Rim,
				true, 1.0f);
		}
		return LayerId + 3;
	}

private:
	void UpdateRetailTexture(const IAcOriginalViewUiAppearance& Appearance, uint32 Index, const FLinearColor& Tint)
	{
		const AcCore::FUiSurface* Surface = Appearance.FindRetailEnumImage(RetailIndicatorArtCategory, Index + 1);
		const uint32 Size = Index < 4 ? 12 : 24;
		if (!Surface || Surface->Width != Size || Surface->Height != Size || Surface->Pixels.size() != Size * Size)
		{
			return;
		}
		TArray<FColor, TInlineAllocator<24 * 24>> Pixels;
		for (const uint32 Pixel : Surface->Pixels)
		{
			Pixels.Add(AcSelectionIndicatorLayout::TintRetailPixel(FColor(Pixel), Tint));
		}
		const int64 ByteCount = Pixels.Num() * sizeof(FColor);
		UTexture2D* Texture = RetailTextures[Index].Get();
		if (Texture)
		{
			FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
			void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
			FMemory::Memcpy(Data, Pixels.GetData(), ByteCount);
			Mip.BulkData.Unlock();
		}
		else
		{
			const TConstArrayView64<uint8> Bytes(reinterpret_cast<const uint8*>(Pixels.GetData()), ByteCount);
			Texture = UTexture2D::CreateTransient(static_cast<int32>(Size), static_cast<int32>(Size),
				PF_B8G8R8A8, NAME_None, Bytes);
			if (!Texture)
			{
				return;
			}
			Texture->SRGB = true;
			Texture->Filter = TF_Nearest;
			Texture->LODGroup = TEXTUREGROUP_UI;
			Texture->NeverStream = true;
			RetailTextures[Index].Reset(Texture);
			RetailBrushes[Index].DrawAs = ESlateBrushDrawType::Image;
			RetailBrushes[Index].SetResourceObject(Texture);
		}
		Texture->UpdateResource();
	}

	int32 PaintRetail(const FGeometry& Geometry, FSlateWindowElementList& Elements, int32 Layer,
		const FWidgetStyle& Style, const FAcSelectionIndicatorPlacement& Placement) const
	{
		FLinearColor Tint = Style.GetColorAndOpacityTint();
		Tint.A *= Placement.Color.A;
		const auto PaintImage = [&](uint32 Index, FVector2f TopLeft, FVector2f Size)
		{
			if (RetailTextures[Index].IsValid())
			{
				const float Scale = Placement.PixelToLocal;
				const FVector2f Pixel = Placement.ViewOrigin +
					FVector2f(FMath::TruncToFloat(TopLeft.X), FMath::TruncToFloat(TopLeft.Y));
				FSlateDrawElement::MakeBox(Elements, Layer,
					Geometry.ToPaintGeometry(Size * Scale, FSlateLayoutTransform(Pixel * Scale)),
					&RetailBrushes[Index], ESlateDrawEffect::None, Tint);
			}
		};
		if (Placement.bOnScreen)
		{
			PaintImage(0, Placement.Corners.TopLeft, GCornerMarkerSize);
			PaintImage(1, Placement.Corners.TopRight, GCornerMarkerSize);
			PaintImage(2, Placement.Corners.BottomLeft, GCornerMarkerSize);
			PaintImage(3, Placement.Corners.BottomRight, GCornerMarkerSize);
		}
		else
		{
			const AcSelectionIndicatorLayout::FRetailArrow Arrow = AcSelectionIndicatorLayout::PlaceRetailArrow(
				Placement.ArrowAngleDegrees, RetailOffscreenSize, Placement.PixelSize);
			PaintImage(Arrow.Image - 1, Arrow.TopLeft, RetailOffscreenSize);
		}
		return Layer;
	}

	TWeakObjectPtr<const UAcSelectionIndicatorDomain> Owner;
	bool bRetail = false;
	TWeakPtr<const IAcOriginalViewUiAppearance> RetailAppearance;
	TOptional<FLinearColor> RetailTint;
	TStrongObjectPtr<UTexture2D> RetailTextures[RetailIndicatorArtCount];
	FSlateBrush RetailBrushes[RetailIndicatorArtCount];
};

class SAcRetailSelectionIndicator final : public SAcSelectionIndicator
{
public:
	SLATE_BEGIN_ARGS(SAcRetailSelectionIndicator) {}
		SLATE_ARGUMENT(TWeakObjectPtr<const UAcSelectionIndicatorDomain>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Initialize(Args._Owner, true);
	}
};

void UAcSelectionIndicatorDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	UseHint = Owner.GetDomain<UAcGamepadUseHintDomain>();
	ResetTarget();
}

void UAcSelectionIndicatorDomain::Deinitialize()
{
	TeardownOverlay();
	ResetTarget();
	Mirror = nullptr;
	UseHint = nullptr;
	Subsystem = nullptr;
}

void UAcSelectionIndicatorDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (CVarSelectionIndicator.GetValueOnGameThread() == 0)
	{
		TeardownOverlay();
		ResetTarget();
		return;
	}
	// Every out-of-world dispatch is followed by OnBridgeLost, which tears the overlay down.
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	constexpr float ChangeSeconds = 0.2f;
	LockShown = FMath::FInterpConstantTo(LockShown, bLockedOn ? 1.0f : 0.0f, Dt, 1.0f / ChangeSeconds);
	if (!Ctx.bInWorld || Reader == nullptr)
	{
		return;
	}

	FAcSelectionIndicatorState State;
	if (Reader->ReadSelectionIndicator(LastSeq, State))
	{
		SelectedIid = State.bValid && State.bHasTarget ? State.TargetIid : 0;
		TargetIid = State.bDisplayOn ? SelectedIid : 0;
		if (SelectedIid != 0)
		{
			Color = State.Color;
			// The sphere is in the object's own frame; C = (x, -y, z) matches the actor transform.
			SphereCenter = FVector(State.SphereCenter.X, -State.SphereCenter.Y, State.SphereCenter.Z)
				* AcUtil::AcToUe;
			SphereRadius = static_cast<double>(State.SphereRadius) * AcUtil::AcToUe;
		}
	}
	UpdateOverlayForView(Subsystem->GetDomain<UAcLegacyViewDomain>());
}

void UAcSelectionIndicatorDomain::UpdateOverlayForView(const UAcLegacyViewDomain* View)
{
	const bool bOriginal = View && View->GetHudPresentationMode() == EAcLegacyViewMode::Original;
	if (bOriginal && !View->IsRetailUiHosted())
	{
		HideOverlay(); // A raw stock frame owns its own indicator.
		return;
	}
	EnsureOverlay(bOriginal);
	if (bOriginal && TargetIid != 0 && Overlay.IsValid())
	{
		StaticCastSharedPtr<SAcSelectionIndicator>(Overlay)->UpdateRetailTint(View->GetNativeUiPreviewAppearance(), Color);
	}
}

void UAcSelectionIndicatorDomain::OnBridgeLost()
{
	TeardownOverlay();
	ResetTarget();
}

bool UAcSelectionIndicatorDomain::ResolvePlacement(
	const FVector2f& LocalSize, bool bRetail, FAcSelectionIndicatorPlacement& OutPlacement) const
{
	OutPlacement.Color = Color;
	OutPlacement.LockedOn = bRetail ? 0.0f : FMath::InterpEaseInOut(0.0f, 1.0f, LockShown, 2.0f);
	return ResolveMarked({TargetIid, SphereCenter, SphereRadius}, LocalSize, bRetail, OutPlacement);
}

bool UAcSelectionIndicatorDomain::ResolveUseMark(const FVector2f& LocalSize, FAcSelectionIndicatorPlacement& OutPlacement) const
{
	if (AimedAt != 0)
	{
		return TargetIid == 0 && ResolveAimMark(LocalSize, OutPlacement);
	}
	if (!UseHint)
	{
		return false;
	}
	const FAcNativeUseHint& Shown = UseHint->GetHint().GetShown();
	if (Shown.ObjectId == TargetIid)
	{
		return false;
	}
	OutPlacement.Color = Shown.Color.CopyWithNewOpacity(UseHint->GetHint().GetMarkOpacity());
	const FVector Center = FVector(Shown.SphereCenter.X, -Shown.SphereCenter.Y, Shown.SphereCenter.Z) * AcUtil::AcToUe;
	return ResolveMarked({Shown.ObjectId, Center, Shown.SphereRadius * AcUtil::AcToUe}, LocalSize, false, OutPlacement) &&
		OutPlacement.bOnScreen;
}

bool UAcSelectionIndicatorDomain::ResolveAimMark(const FVector2f& LocalSize, FAcSelectionIndicatorPlacement& OutPlacement) const
{
	OutPlacement.Color = Color.CopyWithNewOpacity(1.0f);
	return AimedAt != 0 && AimedAt == SelectedIid &&
		ResolveMarked({SelectedIid, SphereCenter, SphereRadius}, LocalSize, false, OutPlacement) && OutPlacement.bOnScreen;
}

bool UAcSelectionIndicatorDomain::ResolveMarked(const FMarked& Marked, const FVector2f& LocalSize, bool bRetail,
	FAcSelectionIndicatorPlacement& OutPlacement) const
{
	if (Marked.Iid == 0 || Mirror == nullptr || Subsystem == nullptr ||
		LocalSize.X <= 0.0f || LocalSize.Y <= 0.0f)
	{
		return false;
	}
	const AActor* Actor = Mirror->FindMirroredActor(Marked.Iid);
	const UWorld* World = Subsystem->GetWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Actor == nullptr || Controller == nullptr || Controller->PlayerCameraManager == nullptr ||
		Viewport == nullptr)
	{
		return false;
	}
	FVector2D PixelSize = FVector2D::ZeroVector;
	Viewport->GetViewportSize(PixelSize);
	if (PixelSize.X <= 0.0 || PixelSize.Y <= 0.0)
	{
		return false;
	}
	const float PixelToLocal = LocalSize.X / static_cast<float>(PixelSize.X);
	const float PositionScale = bRetail ? 1.0f : PixelToLocal;
	// Retail draws the indicator in its 3D view, which Original View renders into the SmartBox's box (#7145, #7206).
	const FIntPoint ViewportPixels(FMath::RoundToInt32(PixelSize.X), FMath::RoundToInt32(PixelSize.Y));
	FIntRect ViewBox(FIntPoint::ZeroValue, ViewportPixels);
	if (const UAcRetailUiDomain* RetailUi = bRetail ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr)
	{
		RetailUi->FindSmartBoxViewBox(ViewportPixels, ViewBox);
	}
	OutPlacement.PixelSize = bRetail ? FVector2f(ViewBox.Size()) : UE::Slate::CastToVector2f(PixelSize);
	OutPlacement.ViewOrigin = bRetail ? FVector2f(ViewBox.Min) : FVector2f::ZeroVector;
	OutPlacement.PixelToLocal = PixelToLocal;
	const FVector2f ScreenSize = bRetail ? OutPlacement.PixelSize : LocalSize;

	// The actor transform is the rendered object frame; the sphere already carries object scale.
	const FVector Center = Actor->GetActorLocation() + Actor->GetActorQuat().RotateVector(Marked.SphereCenter);
	const FMinimalViewInfo& View = Controller->PlayerCameraManager->GetCameraCacheView();
	const UAcCameraDomain* CameraDomain = bRetail ? Subsystem->GetDomain<UAcCameraDomain>() : nullptr;
	const AActor* RetailCamera = CameraDomain ? CameraDomain->GetCameraActor() : nullptr;
	if (bRetail && !RetailCamera)
	{
		return false;
	}
	const FRotationMatrix Axes(RetailCamera ? RetailCamera->GetActorRotation() : View.Rotation);
	const FVector Delta = Center - (RetailCamera ? RetailCamera->GetActorLocation() : View.Location);
	const double Forward = FVector::DotProduct(Delta, Axes.GetScaledAxis(EAxis::X));
	const double Right = FVector::DotProduct(Delta, Axes.GetScaledAxis(EAxis::Y));
	const double Up = FVector::DotProduct(Delta, Axes.GetScaledAxis(EAxis::Z));

	FVector2D CenterPixels = FVector2D::ZeroVector;
	FVector2D EdgePixels = FVector2D::ZeroVector;
	bool bProjected = false;
	if (Forward > 1.0)
	{
		if (bRetail)
		{
			const ULocalPlayer* LocalPlayer = Controller->GetLocalPlayer();
			FSceneViewProjectionData Projection;
			if (!LocalPlayer || !Viewport->Viewport || !LocalPlayer->GetProjectionData(Viewport->Viewport, Projection))
			{
				return false;
			}
			// In the box's own pixels, as the scene renders it.
			const FVector2D Scale = AcOriginalViewProjection::GetPixelScale(Projection.ProjectionMatrix.M[0][0],
				Projection.ProjectionMatrix.M[1][1], ViewportPixels, ViewBox);
			if (const TOptional<FVector2D> Projected = AcOriginalViewProjection::ProjectToBox(Right, Up, Forward, Scale,
				ViewBox))
			{
				CenterPixels = *Projected;
				EdgePixels = CenterPixels + FVector2D(Marked.SphereRadius * Scale.X / Forward, 0.0);
				bProjected = true;
			}
		}
		else
		{
			bProjected = Controller->ProjectWorldLocationToScreen(Center, CenterPixels) &&
				Controller->ProjectWorldLocationToScreen(
					Center + Axes.GetScaledAxis(EAxis::Y) * Marked.SphereRadius, EdgePixels);
		}
	}
	if (bProjected)
	{
		const FVector2f ScreenCenter = UE::Slate::CastToVector2f(CenterPixels) * PositionScale;
		const float Radius = static_cast<float>(FVector2D::Distance(CenterPixels, EdgePixels)) * PositionScale;
		const FBox2f Rect(ScreenCenter - FVector2f(Radius), ScreenCenter + FVector2f(Radius));
		if (Rect.Max.X >= 0.0f && Rect.Min.X <= ScreenSize.X &&
			Rect.Max.Y >= 0.0f && Rect.Min.Y <= ScreenSize.Y)
		{
			OutPlacement.bOnScreen = true;
			OutPlacement.Corners = AcSelectionIndicatorLayout::PlaceCorners(
				Rect, GCornerMarkerSize, ScreenSize, GScreenMargin);
			return true;
		}
	}
	OutPlacement.bOnScreen = false;
	OutPlacement.ArrowAngleDegrees = AcSelectionIndicatorLayout::OffscreenAngleDegrees(Right, Up, Forward);
	if (!bRetail)
	{
		const float ArrowExtent = FMath::Max(GArrowSize.X, GArrowSize.Y);
		OutPlacement.ArrowCenter = AcSelectionIndicatorLayout::PlaceArrow(
			OutPlacement.ArrowAngleDegrees, FVector2f(ArrowExtent), LocalSize, GScreenMargin);
	}
	return true;
}

TSharedRef<SWidget> UAcSelectionIndicatorDomain::CreateOverlay(bool bRetail) const
{
	if (bRetail)
	{
		return SNew(SAcRetailSelectionIndicator).Owner(this);
	}
	return SNew(SAcSelectionIndicator).Owner(this);
}

void UAcSelectionIndicatorDomain::EnsureOverlay(bool bRetail)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Overlay.IsValid() && bOverlayUsesRetailArt == bRetail && OverlayViewport.Get() == Viewport)
	{
		return;
	}
	HideOverlay();
	if (Viewport == nullptr)
	{
		return; // no viewport yet (early load) -- try again next tick
	}
	TSharedPtr<SWidget>& Kept = bRetail ? RetailOverlay : ModernOverlay;
	if (!Kept.IsValid())
	{
		Kept = CreateOverlay(bRetail);
	}
	Overlay = Kept;
	bOverlayUsesRetailArt = bRetail;
	Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), GOverlayZOrder);
	OverlayViewport = Viewport;
}

void UAcSelectionIndicatorDomain::HideOverlay()
{
	if (Overlay.IsValid())
	{
		if (UGameViewportClient* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
}

void UAcSelectionIndicatorDomain::TeardownOverlay()
{
	HideOverlay();
	ModernOverlay.Reset();
	RetailOverlay.Reset();
}

void UAcSelectionIndicatorDomain::ResetTarget()
{
	LastSeq = 0;
	TargetIid = 0;
	SelectedIid = 0;
	LockShown = 0.0f;
}

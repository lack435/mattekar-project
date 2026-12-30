#include "AcMapSurface.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Reply.h"
#include "AcMapModel.h"
#include "AcMapInteraction.h"
#include "AcMapMarkerGlyphs.h"
#include "AcMapAtlas.h"
#include "AcMapPlaceLabels.h"
#include "AcMapPlayerArrow.h"
#include "AcMapCoordinates.h"
#include "AcMapSurfaceLabels.h"
#include "AcMapSymbolGrid.h"
#include "AcTextStyle.h"
#include "MattekarMapSubsystem.h"
#include "MattekarMapRuntimeProof.h"
#include "Rendering/DrawElements.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"

namespace
{
	constexpr double MapTileOverlap = 0.25;

	double MapAxisOrigin(double CenterPixels, double SurfacePixels)
	{
		// Keep the selected map point at the viewport center even when the whole
		// world is smaller than the surface. Hard-centering the overview makes the
		// rendered origin disagree with cursor-centered zoom as soon as the map
		// becomes letterboxed.
		return CenterPixels - SurfacePixels * 0.5;
	}

	FVector2D MapViewOrigin(const FVector2D& CenterNormalized, double WorldPixels,
		const FVector2D& SurfaceSize)
	{
		return FVector2D(
			MapAxisOrigin(CenterNormalized.X * WorldPixels, SurfaceSize.X),
			MapAxisOrigin((1.0 - CenterNormalized.Y) * WorldPixels, SurfaceSize.Y));
	}

	FVector2D MapZoomPointer(const FVector2D& Pointer, const FVector2D& Origin,
		double WorldPixels, const FVector2D& SurfaceSize)
	{
		return FVector2D(
			FMath::Clamp(Pointer.X, FMath::Max(0.0, -Origin.X),
				FMath::Min(SurfaceSize.X, WorldPixels - Origin.X)),
			FMath::Clamp(Pointer.Y, FMath::Max(0.0, -Origin.Y),
				FMath::Min(SurfaceSize.Y, WorldPixels - Origin.Y)));
	}

	int32 MapDisplayToSouthY(int32 TileCount, int32 DisplayY)
	{
		return TileCount - 1 - DisplayY;
	}

	FBox2f MapAncestorUv(int32 Level, int32 DisplayX, int32 SouthY,
		int32 AncestorLevel)
	{
		const int32 Delta = AncestorLevel - Level;
		const int32 Scale = 1 << Delta;
		const float U0 = static_cast<float>(DisplayX % Scale) / Scale;
		const int32 ChildSouth = SouthY % Scale;
		const float V0 = static_cast<float>(Scale - 1 - ChildSouth) / Scale;
		return FBox2f(FVector2f(U0, V0),
			FVector2f(U0 + 1.0f / Scale, V0 + 1.0f / Scale));
	}

	void DrawMapRing(FSlateWindowElementList& Elements, int32 Layer,
		const FGeometry& Geometry, const FVector2D& Center, double Radius,
		const FLinearColor& Color, bool bEmphasized)
	{
		TArray<FVector2f> Ring;
		const FVector2f C(static_cast<float>(Center.X), static_cast<float>(Center.Y));
		for (int32 Index = 0; Index <= 16; ++Index)
		{
			const float Angle = UE_TWO_PI * static_cast<float>(Index) / 16.0f;
			Ring.Add(C + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) *
				static_cast<float>(Radius));
		}
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
			Ring, ESlateDrawEffect::None, FLinearColor::Black, true,
			bEmphasized ? 6.0f : 4.0f);
		if (bEmphasized)
		{
			FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(),
				Ring, ESlateDrawEffect::None, FLinearColor::White, true, 4.0f);
		}
		FSlateDrawElement::MakeLines(Elements, Layer + 2, Geometry.ToPaintGeometry(),
			MoveTemp(Ring), ESlateDrawEffect::None, Color, true, 2.0f);
	}
}

class SAcMapSurface final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcMapSurface) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UAcMapSurface>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		// P7B: the surface ticks so it can ease the visual zoom toward the model's
		// discrete target while keeping the cursor's world anchor fixed.
		SetCanTick(true);
		SetClipping(EWidgetClipping::ClipToBoundsAlways);
		SetAccessibleBehavior(EAccessibleBehavior::Custom,
			TAttribute<FText>::CreateLambda([WeakOwner = Owner]()
			{
				if (WeakOwner.IsValid())
				{
					if (UMattekarMapSubsystem* Subsystem = WeakOwner->GetMapSubsystem())
					{
						const FString Details = Subsystem->GetPoiDetails();
						if (!Details.IsEmpty())
						{
							return FText::Format(NSLOCTEXT("MattekarMap", "SurfaceAccessibleDetails",
								"World map. {0}"), FText::FromString(Details));
						}
					}
				}
				return NSLOCTEXT("MattekarMap", "SurfaceAccessible", "World Map");
			}));
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(768.0, 640.0);
	}

	virtual void Tick(const FGeometry& AllottedGeometry, const double,
		const float InDeltaTime) override
	{
		UAcMapModel* Model = Owner.IsValid() ? Owner->GetMapModel() : nullptr;
		if (Model == nullptr || !Model->IsReady())
		{
			// Re-seed from the model when the map next becomes ready, so reopening the
			// map is centered without animating from a stale view.
			bVisualInitialized = false;
			bAnimatingZoom = false;
			bHasPendingZoomCursor = false;
			return;
		}
		const FVector2D Size = AllottedGeometry.GetLocalSize();
		if (Size.X <= 0.0 || Size.Y <= 0.0)
		{
			return;
		}
		const int32 TargetZoom = Model->GetZoomLevel();
		const FVector2D TargetCenter = Model->GetCenterNormalized();
		if (!bVisualInitialized)
		{
			VisualZoom = static_cast<double>(TargetZoom);
			VisualCenter = TargetCenter;
			LastTargetZoom = TargetZoom;
			bVisualInitialized = true;
			bHasPendingZoomCursor = false;
			// Recompute feedback against the freshly-seeded ready view so a stationary
			// cursor is not left with stale/missing coordinates across a readiness flip.
			RefreshHoverAndCoordinatesFromCache(AllottedGeometry);
			return;
		}
		bool bViewChanged = false;
		// A cluster/POI activation (subsystem) or a double-click (surface) requests a fly-to;
		// it is considered alongside zoom changes so a pure pan can start an animation too.
		// Peek the request here -- it is only consumed once actually honored (below), so a
		// request that races a gesture-settle or a wheel is deferred rather than dropped.
		UMattekarMapSubsystem* MapSubsystem = Owner.IsValid() ? Owner->GetMapSubsystem() : nullptr;
		const bool bFlyToPending =
			(MapSubsystem != nullptr && MapSubsystem->IsMapFlyToPending()) || bPendingSurfaceFlyTo;
		if (TargetZoom != LastTargetZoom || bFlyToPending)
		{
			if (!CapturedButtons.IsEmpty())
			{
				// A pointer gesture owns the surface (e.g. a wheel during a drag). Do not
				// animate over it -- settle straight onto the target so the gesture's own
				// view math stays authoritative. Leave a fly-to request pending so it is
				// honored once the gesture ends.
				bAnimatingZoom = false;
				bHasPendingZoomCursor = false;
				VisualZoom = static_cast<double>(TargetZoom);
				VisualCenter = TargetCenter;
				bViewChanged = true;
				LastTargetZoom = TargetZoom;
			}
			else
			{
				// A pending wheel cursor is the newer intent and takes precedence; the stale
				// fly-to is then dropped deliberately (latest input wins). Snapshot the wheel
				// flag first -- BeginZoomAnimation clears it, so the later consume check must
				// use the snapshot, not the (now-cleared) member.
				const bool bWheelPending = bHasPendingZoomCursor;
				const bool bDoFlyTo = bFlyToPending && !bWheelPending;
				if (BeginZoomAnimation(Size, TargetZoom, TargetCenter, bDoFlyTo))
				{
					// Instant settle (no delta) changed the view directly.
					bViewChanged = true;
				}
				LastTargetZoom = TargetZoom;
				// Consume the fly-to request only now that it has been acted on (honored, or
				// superseded by a wheel), so it is never silently lost or left to fire later.
				if (bDoFlyTo || bWheelPending)
				{
					if (MapSubsystem != nullptr) MapSubsystem->ConsumeMapFlyTo();
					bPendingSurfaceFlyTo = false;
				}
			}
		}
		if (bAnimatingZoom && AnimMode == EMapZoomMode::CursorAnchored &&
			!TargetCenter.Equals(AnimModelCenter, UE_DOUBLE_SMALL_NUMBER))
		{
			// The model center moved externally (e.g. Follow/recenter) during a
			// cursor-anchored zoom. Hand off to CenterAnchored so the ease tracks the live
			// target instead of the now-stale cursor anchor and never jumps at settle.
			AnimMode = EMapZoomMode::CenterAnchored;
			AnimAnchorScreen = Size * 0.5;
		}
		if (bAnimatingZoom)
		{
			// Exponential (FInterpTo-style) ease: move a fraction of the remaining distance
			// each frame -- fast start, soft settle. FlyTo pans slower so the glide reads.
			const double Speed = AnimMode == EMapZoomMode::FlyTo
				? AcMapInteraction::FlyToInterpSpeed : AcMapInteraction::ZoomInterpSpeed;
			const double Step = FMath::Clamp(
				static_cast<double>(FMath::Max(InDeltaTime, 0.0f)) * Speed, 0.0, 1.0);
			const double Target = static_cast<double>(TargetZoom);
			bool bSettled = false;
			if (AnimMode == EMapZoomMode::CursorAnchored)
			{
				VisualZoom += (Target - VisualZoom) * Step;
				// Fixed anchor captured in the current view -- pins the cursor's world point.
				VisualCenter = AcMapInteraction::SolveCenterForAnchor(VisualZoom, Size,
					AnimAnchorWorld, AnimAnchorScreen);
				bSettled = FMath::Abs(VisualZoom - Target) <= AcMapInteraction::ZoomSnapThreshold;
			}
			else if (AnimMode == EMapZoomMode::CenterAnchored)
			{
				VisualZoom += (Target - VisualZoom) * Step;
				// Re-derive the anchor world from the live target each frame so a follow
				// update that moves the target center mid-ease is tracked.
				const FVector2D AnchorWorld = AcMapInteraction::AnchorWorldForScreen(
					Target, TargetCenter, Size, AnimAnchorScreen);
				VisualCenter = AcMapInteraction::SolveCenterForAnchor(VisualZoom, Size,
					AnchorWorld, AnimAnchorScreen);
				bSettled = FMath::Abs(VisualZoom - Target) <= AcMapInteraction::ZoomSnapThreshold;
			}
			else // FlyTo: glide the pan; once it is mostly there, overlap the zoom in over the
			{    // tail of the pan (so the zoom starts before the pan fully settles).
				// The pan is corrected for the zoom-scale change each frame so it converges in
				// SCREEN space: without this, the growing zoom re-inflates the on-screen
				// distance still to cover and the pan never appears to finish.
				const double WorldBefore =
					AcMapInteraction::WorldPixelsForZoomContinuous(VisualZoom);
				if (!bFlyToZoomStarted)
				{
					const double Initial = FVector2D::Distance(AnimStartCenter, TargetCenter);
					const double Remaining = FVector2D::Distance(VisualCenter, TargetCenter);
					if (Initial <= UE_DOUBLE_KINDA_SMALL_NUMBER ||
						Remaining <= Initial * (1.0 - AcMapInteraction::FlyToPanHandoff))
					{
						bFlyToZoomStarted = true;
					}
				}
				if (bFlyToZoomStarted)
				{
					// Normalize the zoom speed by the jump distance so a bigger jump takes
					// proportionally longer (consistent pace) rather than rushing at a higher
					// velocity; FlyToZoomSpeed sets how snappy that pace is.
					const double ZoomLevels = FMath::Max(1.0, FMath::Abs(Target - AnimStartZoom));
					const double FlyZoomStep = FMath::Clamp(
						static_cast<double>(FMath::Max(InDeltaTime, 0.0f)) *
						AcMapInteraction::FlyToZoomSpeed / ZoomLevels, 0.0, 1.0);
					VisualZoom += (Target - VisualZoom) * FlyZoomStep;
				}
				const double WorldAfter =
					AcMapInteraction::WorldPixelsForZoomContinuous(VisualZoom);
				const double Correction = WorldAfter > 0.0 ? WorldBefore / WorldAfter : 1.0;
				FVector2D NormOffset = TargetCenter - VisualCenter;
				NormOffset *= (1.0 - Step) * Correction;
				VisualCenter = FVector2D(
					FMath::Clamp(TargetCenter.X - NormOffset.X, 0.0, 1.0),
					FMath::Clamp(TargetCenter.Y - NormOffset.Y, 0.0, 1.0));
				const double PanPixels =
					FVector2D::Distance(VisualCenter, TargetCenter) * WorldAfter;
				bSettled = bFlyToZoomStarted &&
					FMath::Abs(VisualZoom - Target) <= AcMapInteraction::ZoomSnapThreshold &&
					PanPixels <= AcMapInteraction::CenterSnapPixels;
			}
			if (bSettled)
			{
				// Land exactly on the authoritative target with no residual snap.
				bAnimatingZoom = false;
				bFlyToZoomStarted = false;
				VisualZoom = Target;
				VisualCenter = TargetCenter;
			}
			bViewChanged = true;
		}
		else
		{
			// Idle: mirror pan/follow/recenter (center-only changes) immediately.
			if (!VisualCenter.Equals(TargetCenter, UE_DOUBLE_SMALL_NUMBER))
			{
				VisualCenter = TargetCenter;
				bViewChanged = true;
			}
			if (!FMath::IsNearlyEqual(VisualZoom, static_cast<double>(TargetZoom)))
			{
				VisualZoom = static_cast<double>(TargetZoom);
				bViewChanged = true;
			}
		}
		if (bViewChanged)
		{
			// Any view change under a stationary cursor -- animation frame, gesture-owned
			// settle, or follow/recenter mirror -- must refresh hover/coordinates so no
			// stale readout survives until the next mouse move.
			RefreshHoverAndCoordinatesFromCache(AllottedGeometry);
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	void ResetPointerGesture()
	{
		const bool bOwnedMouseCapture = HasMouseCapture();
		bDragging = false;
		CapturedButtons.Reset();
		if (Owner.IsValid())
		{
			if (UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem())
			{
				if (bDraggingMarker)
				{
					FString Diagnostic;
					Subsystem->FinishPersonalMarkerDrag(false, Diagnostic);
				}
				Subsystem->SetMapPointerGestureActive(false);
			}
			if (UAcMapModel* Model = Owner->GetMapModel())
			{
				Model->SetCursorCoordinates(false);
			}
		}
		bDraggingMarker = false;
		bRightClickPlacement = false;
		bRightClickMoved = false;
		if (bOwnedMouseCapture && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ReleaseMouseCapture();
		}
	}

	virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override
	{
		ResetPointerGesture();
	}

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry,
		const FSlateRect&, FSlateWindowElementList& Elements, int32 Layer,
		const FWidgetStyle& Style, bool) const override
	{
		UMattekarMapSubsystem* Subsystem = Owner.IsValid() ? Owner->GetMapSubsystem() : nullptr;
		UAcMapModel* Model = Subsystem != nullptr ? Subsystem->GetMapModel() : nullptr;
		const FVector2f Size = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
		FSlateBrush SolidBrush;
		SolidBrush.DrawAs = ESlateBrushDrawType::Box;
		FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), &SolidBrush,
			ESlateDrawEffect::None, AcMapAtlas::SeaGround(Style.GetColorAndOpacityTint().A));
		if (Subsystem == nullptr || Model == nullptr || !Model->IsReady())
		{
			return Layer;
		}
		// The subsystem came from the owner, so it is valid here.
		const AcMapAtlas::FArt& Art = Owner->GetAtlasArt();

		// Render from the interpolated visual view (P7B). Tile level tracks the rounded
		// visual zoom so the on-screen tile count stays bounded (~0.71x-1.41x native)
		// through an animation; the continuous world size scales the placement smoothly.
		const int32 TileLevel = CurrentTileLevel();
		const int32 TileCount = 1 << (8 - TileLevel);
		const double WorldPixels = CurrentWorldPixels();
		const double TilePixels = WorldPixels / static_cast<double>(TileCount);
		const FVector2D SurfaceSize(Size.X, Size.Y);
		const FVector2D Origin = MapViewOrigin(CurrentCenter(), WorldPixels, SurfaceSize);
		const int32 MinDisplayX = FMath::Max(0,
			FMath::FloorToInt(Origin.X / TilePixels));
		const int32 MinDisplayY = FMath::Max(0,
			FMath::FloorToInt(Origin.Y / TilePixels));
		const int32 MaxDisplayX = FMath::Min(TileCount - 1,
			FMath::FloorToInt((Origin.X + Size.X) / TilePixels));
		const int32 MaxDisplayY = FMath::Min(TileCount - 1,
			FMath::FloorToInt((Origin.Y + Size.Y) / TilePixels));
		for (int32 DisplayY = MinDisplayY; DisplayY <= MaxDisplayY; ++DisplayY)
		{
			for (int32 DisplayX = MinDisplayX; DisplayX <= MaxDisplayX; ++DisplayX)
			{
				const int32 SouthY = MapDisplayToSouthY(TileCount, DisplayY);
				const FMattekarMapTileKey Key{TileLevel, DisplayX, SouthY};
				Subsystem->RequestTile(Key);
				UTexture2D* Texture = Subsystem->FindTile(Key);
				FBox2f Uv(FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));
				if (Texture == nullptr)
				{
					// An ancestor supplies complete low-resolution coverage while this detail tile loads.
					for (int32 AncestorLevel = TileLevel + 1;
						AncestorLevel <= 8 && Texture == nullptr; ++AncestorLevel)
					{
						const int32 Delta = AncestorLevel - TileLevel;
						const int32 Scale = 1 << Delta;
						const FMattekarMapTileKey Ancestor{AncestorLevel, DisplayX / Scale, SouthY / Scale};
						Subsystem->RequestTile(Ancestor);
						Texture = Subsystem->FindTile(Ancestor);
						if (Texture != nullptr)
						{
							Uv = MapAncestorUv(TileLevel, DisplayX, SouthY, AncestorLevel);
						}
					}
				}
				if (Texture != nullptr)
				{
					FSlateBrush Brush;
					Brush.DrawAs = ESlateBrushDrawType::Image;
					Brush.SetResourceObject(Texture);
					Brush.ImageSize = FVector2D(TilePixels, TilePixels);
					Brush.SetUVRegion(Uv);
					const FVector2D Position(
						DisplayX * TilePixels - Origin.X,
						DisplayY * TilePixels - Origin.Y);
					FSlateDrawElement::MakeBox(Elements, Layer + 1,
						Geometry.ToPaintGeometry(
							FVector2D(TilePixels + MapTileOverlap,
								TilePixels + MapTileOverlap),
							FSlateLayoutTransform(Position)),
						&Brush, ESlateDrawEffect::None, FLinearColor::White);
				}
			}
		}
		AcMapAtlas::DrawPage(Elements, Layer + 1, Geometry, Art, Style.GetColorAndOpacityTint().A, Origin, WorldPixels);
		// Locations a little beyond the view too: the symbol grid can move one in from outside it (a few cells at
		// most), and a symbol on the edge is half in view.
		const double Reach = 3.0 * AcMapSymbolGrid::CellPixels(TileLevel) /
			AcMapInteraction::WorldPixelsForZoom(TileLevel);
		const FBox2D VisibleBounds(
			FVector2D(FMath::Clamp(Origin.X / WorldPixels - Reach, 0.0, 1.0),
				FMath::Clamp(1.0 - (Origin.Y + Size.Y) / WorldPixels - Reach, 0.0, 1.0)),
			FVector2D(FMath::Clamp((Origin.X + Size.X) / WorldPixels + Reach, 0.0, 1.0),
				FMath::Clamp(1.0 - Origin.Y / WorldPixels + Reach, 0.0, 1.0)));
		TArray<FMattekarMapPoiFeature> PoiFeatures;
		Subsystem->QueryPoiFeatures(TileLevel, VisibleBounds, PoiFeatures);
		// Place names (ADR 0026): each location named at this zoom, fading in over the last zoom step, and every
		// symbol drawn, which a name must not cover.
		TArray<AcMapPlaceLabels::FCandidate> LabelCandidates;
		TArray<float> LabelAlphas;
		TArray<AcMapPlaceLabels::FObstacle> Symbols;
		const double ContinuousZoom = CurrentZoom();
		// Each symbol drawn where the symbol grid puts it, easing back to its place as the view closes in
		// (AcMapSymbolGrid); the hit test uses the same strength.
		const double GridStrength = AcMapSymbolGrid::Strength(ContinuousZoom);
		for (int32 FeatureIndex = 0; FeatureIndex < PoiFeatures.Num(); ++FeatureIndex)
		{
			const FMattekarMapPoiFeature& Feature = PoiFeatures[FeatureIndex];
			const FVector2D Placed = Feature.Normalized + Feature.GridOffset * GridStrength;
			const FVector2D Screen(Placed.X * WorldPixels - Origin.X, (1.0 - Placed.Y) * WorldPixels - Origin.Y);
			const bool bHovered = Subsystem->IsPoiHovered(Feature.Id);
			const bool bFocused = Subsystem->IsPoiFocused(Feature.Id);
			const bool bPinned = Subsystem->IsPoiPinned(Feature.Id);
			const bool bEmphasized = bHovered || bFocused || bPinned;
			if (Feature.Category == TEXT("region"))
			{
				AcMapSurfaceLabels::DrawRegionLabel(Elements, Layer + 2, Geometry, Screen, Feature.Name, TileLevel,
					bEmphasized);
				const FVector2D RegionSize = AcMapSurfaceLabels::MeasureRegionLabel(Feature.Name, TileLevel);
				Symbols.Add({FBox2D(Screen - RegionSize * 0.5, Screen + RegionSize * 0.5),
					AcMapPlaceLabels::FObstacle::AlwaysClear});
				continue;
			}
			// One bounded size curve drives drawing, hover, hit test, cluster separation,
			// and focused-feature geometry (P7B). The emphasis bump keeps the same shared
			// base so a hovered/focused symbol grows from -- never disagrees with -- it.
			const double BaseMarkerSize =
				AcMapInteraction::EffectivePoiPixelSize(TileLevel, Feature.Count > 1);
			const double MarkerSize = BaseMarkerSize + (bPinned ? 6.0 : bFocused ? 4.0 : bHovered ? 2.0 : 0.0);
			// The painted symbol is drawn larger than the glyph size; a name keeps clear of its ink.
			const double ArtSize = MarkerSize * AcMapInteraction::PoiArtScale;
			const double SymbolHalf = ArtSize * AcMapInteraction::PoiArtInkShare * 0.5;
			// A pin points at its spot with its tip, so it is drawn above it; the rest are centred on theirs.
			const FString SymbolKey = Feature.Count > 1 ? FString(TEXT("group")) : Feature.IconKey;
			const FVector2D Drawn = Screen - FVector2D(0.0, AcMapAtlas::SymbolLift(SymbolKey) * ArtSize);
			Symbols.Add({FBox2D(Drawn - FVector2D(SymbolHalf), Drawn + FVector2D(SymbolHalf)),
				AcMapPlaceLabels::LabelPriority(Feature.Category, Feature.Origin)});
			if (Feature.Count == 1)
			{
				// A hovered, focused or pinned location is always named: the Map's hover label.
				const float Alpha = bEmphasized ? 1.0f : AcMapPlaceLabels::LabelAlpha(
					AcMapPlaceLabels::MaximumLabelLevel(Feature.Category, Feature.Origin), ContinuousZoom);
				if (Alpha > 0.0f && !Feature.Name.IsEmpty())
				{
					AcMapPlaceLabels::FCandidate& Candidate = LabelCandidates.AddDefaulted_GetRef();
					Candidate.Index = FeatureIndex;
					Candidate.Anchor = Drawn;
					Candidate.IconHalf = SymbolHalf;
					Candidate.TextSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(
						Feature.Name, AcMapSurfaceLabels::PlaceLabelFont(Feature.Category, Alpha));
					Candidate.Priority = AcMapPlaceLabels::LabelPriority(Feature.Category, Feature.Origin);
					Candidate.bEmphasized = bEmphasized;
					LabelAlphas.Add(Alpha);
				}
			}
			FLinearColor Color(0.35f, 0.75f, 1.0f, 0.95f);
			if (Feature.Origin == EAcMapPoiOrigin::Personal)
			{
				Color = AcMapMarkerGlyphs::PersonalColor(Feature.ColorKey);
			}
			else if (Feature.Category == TEXT("city")) Color = FLinearColor(0.95f, 0.78f, 0.25f, 0.95f);
			else if (Feature.Category == TEXT("portal_hub")) Color = FLinearColor(0.7f, 0.35f, 1.0f, 0.95f);
			else if (Feature.Category == TEXT("outpost")) Color = FLinearColor(0.3f, 0.85f, 0.55f, 0.95f);
			else if (Feature.Category == TEXT("landmark")) Color = FLinearColor(0.95f, 0.48f, 0.3f, 0.95f);
			else if (Feature.Category == TEXT("lifestone")) Color = FLinearColor(0.35f, 0.7f, 1.0f, 0.98f);
			else if (Feature.Category == TEXT("vendor")) Color = FLinearColor(0.98f, 0.9f, 0.55f, 0.98f);
			else if (Feature.Category == TEXT("dungeon")) Color = FLinearColor(0.85f, 0.32f, 0.28f, 0.98f);
			else if (Feature.Category == TEXT("settlement")) Color = FLinearColor(0.82f, 0.68f, 0.5f, 0.98f);
			// The painted ink symbols (ue/SourceArt/Mattekar/UI/MapSymbols), a personal marker's filled with its colour;
			// the line glyphs only while the art is missing.
			const FLinearColor ArtTint = Feature.Origin == EAcMapPoiOrigin::Personal ? Color : FLinearColor::White;
			if (AcMapAtlas::DrawSymbolArt(Elements, Layer + 3, Geometry, Art, SymbolKey, Drawn, ArtSize, ArtTint))
			{
				if (Feature.Count > 1)
				{
					const FString Count = Feature.Count < 10 ? FString::FromInt(Feature.Count) : TEXT("+");
					FSlateDrawElement::MakeText(Elements, Layer + 8, Geometry.ToPaintGeometry(FVector2D(MarkerSize, MarkerSize),
						FSlateLayoutTransform(Drawn + FVector2D(Count.Len() == 1 ? -2.5 : -4.0, -5.0))), Count,
						AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud, 8),
						ESlateDrawEffect::None, AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentInk, 1.0f));
				}
			}
			else if (Feature.Count > 1)
			{
				const double RingRadius = MarkerSize * 0.32;
				DrawMapRing(Elements, Layer + 2, Geometry,
					Screen + FVector2D(-RingRadius * 0.55, -RingRadius * 0.35),
					RingRadius, Color, bEmphasized);
				DrawMapRing(Elements, Layer + 3, Geometry,
					Screen + FVector2D(RingRadius * 0.55, -RingRadius * 0.35),
					RingRadius, Color, bEmphasized);
				DrawMapRing(Elements, Layer + 4, Geometry,
					Screen + FVector2D(0.0, RingRadius * 0.45),
					RingRadius * 1.15, Color, bEmphasized);
				const FString Glyph = Feature.Count < 10 ? FString::FromInt(Feature.Count) : TEXT("+");
				const FVector2D GlyphPosition = Screen + FVector2D(
					Glyph.Len() == 1 ? -2.5 : -4.0, -3.5 + RingRadius * 0.45);
				FSlateDrawElement::MakeText(Elements, Layer + 7,
					Geometry.ToPaintGeometry(FVector2D(MarkerSize, MarkerSize),
						FSlateLayoutTransform(GlyphPosition + FVector2D(1.0, 1.0))),
					Glyph, AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge,
						AcTextStyle::EAcTextSurface::Hud, 8),
					ESlateDrawEffect::None, FLinearColor::Black);
				FSlateDrawElement::MakeText(Elements, Layer + 8,
					Geometry.ToPaintGeometry(FVector2D(MarkerSize, MarkerSize),
						FSlateLayoutTransform(GlyphPosition)),
					Glyph, AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge,
						AcTextStyle::EAcTextSurface::Hud, 8),
					ESlateDrawEffect::None, FLinearColor::White);
			}
			else
			{
				AcMapMarkerGlyphs::DrawIcon(Elements, Layer + 3, Geometry,
					Screen - FVector2D(0.0, AcMapMarkerGlyphs::PointLift(Feature.IconKey) * MarkerSize), MarkerSize,
					Feature.IconKey, Color, bEmphasized);
			}
		}
		if (Model->HasPlayerPosition())
		{
			// The player's arrow (drawn over everything below) is never covered by a name.
			const FVector2D Player = Model->GetPlayerPositionNormalized();
			const FVector2D PlayerScreen(Player.X * WorldPixels - Origin.X, (1.0 - Player.Y) * WorldPixels - Origin.Y);
			Symbols.Add({FBox2D(PlayerScreen - FVector2D(AcMapPlayerArrow::HaloRadius),
				PlayerScreen + FVector2D(AcMapPlayerArrow::HaloRadius)),
				AcMapPlaceLabels::FObstacle::AlwaysClear});
		}
		TArray<AcMapPlaceLabels::FPlacement> Placements;
		AcMapPlaceLabels::Place(LabelCandidates, Symbols, SurfaceSize, Placements);
		for (const AcMapPlaceLabels::FPlacement& Placement : Placements)
		{
			const int32 CandidateIndex = LabelCandidates.IndexOfByPredicate(
				[&Placement](const AcMapPlaceLabels::FCandidate& Candidate) { return Candidate.Index == Placement.Index; });
			const FMattekarMapPoiFeature& Feature = PoiFeatures[Placement.Index];
			const float Alpha = LabelAlphas[CandidateIndex];
			const bool bEmphasized = LabelCandidates[CandidateIndex].bEmphasized;
			FSlateDrawElement::MakeText(Elements, Layer + 8,
				Geometry.ToPaintGeometry(LabelCandidates[CandidateIndex].TextSize, FSlateLayoutTransform(Placement.Position)),
				Feature.Name, AcMapSurfaceLabels::PlaceLabelFont(Feature.Category, Alpha), ESlateDrawEffect::None,
				AcTextStyle::Color(bEmphasized ? AcTextStyle::EAcPaletteRole::DocumentLink
					: AcTextStyle::EAcPaletteRole::DocumentInk, Alpha));
		}
		// Over the locations and their names, under the player's arrow (drawn after it, from the same layer).
		AcMapAtlas::DrawRose(Elements, Layer + 8, Geometry, Art, Style.GetColorAndOpacityTint().A);
		if (Model->HasPlayerPosition())
		{
			const FVector2D Player = Model->GetPlayerPositionNormalized();
			const FVector2D Screen(Player.X * WorldPixels - Origin.X,
				(1.0 - Player.Y) * WorldPixels - Origin.Y);
			const double Margin = AcMapPlayerArrow::HaloRadius;
			if (Screen.X >= -Margin && Screen.Y >= -Margin && Screen.X <= Size.X + Margin && Screen.Y <= Size.Y + Margin)
			{
				// Over every symbol and name. A retained approximate position (SeenOutside building) draws
				// translucent so it reads as less authoritative than a live retail-owned marker.
				return AcMapPlayerArrow::Draw(Elements, Layer + 9, Geometry, Screen, Model->HasPlayerHeading(),
					Model->GetPlayerHeadingDegrees(), Model->IsPlayerPositionApproximate() ? 0.45f : 1.0f);
			}
		}
		return Layer + 8;
	}

	virtual FReply OnMouseButtonDown(const FGeometry& Geometry,
		const FPointerEvent& Event) override
	{
		// A gesture always begins on a settled view: cancel any in-flight zoom animation
		// so a drag/marker/placement is never fought or snapped by the interpolation, then
		// refresh hover/coordinates against the settled view so no stale readout survives.
		SettleZoomAnimation();
		HoverLocal = UE::Slate::CastToVector2f(
			Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		bHasHoverLocal = true;
		RefreshHoverAndCoordinatesFromCache(Geometry);
		CapturedButtons.Add(Event.GetEffectingButton());
		if (Owner.IsValid())
		{
			if (UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem())
			{
				Subsystem->SetMapPointerGestureActive(true);
			}
		}
		if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			LastPointer = UE::Slate::CastToVector2f(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
			PressPointer = LastPointer;
			bDidDrag = false;
			bDraggingMarker = false;
			if (Owner.IsValid())
			{
				UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem();
				UAcMapModel* Model = Owner->GetMapModel();
				FVector2D Normalized;
				double WorldPixels = 0.0;
				FMattekarMapPoiFeature Feature;
				const int32 HitLevel = CurrentTileLevel();
				if (Subsystem != nullptr && Model != nullptr &&
					PointerToNormalized(Geometry, Event, Normalized, WorldPixels) &&
					WorldPixels > 0.0 &&
					FindPoiAt(*Subsystem, HitLevel, Normalized, WorldPixels, Feature))
				{
					// The marker keeps the point grabbed (its pin's head, say) under the pointer as it moves.
					bDraggingMarker = Subsystem->BeginPersonalMarkerDrag(Feature, Normalized);
				}
			}
			bDragging = !bDraggingMarker;
		}
		else if (Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			RightClickPressPointer = UE::Slate::CastToVector2f(
				Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
			bRightClickMoved = false;
			double WorldPixels = 0.0;
			bRightClickPlacement = PointerToNormalized(Geometry, Event,
				RightClickNormalized, WorldPixels);
		}
		return FReply::Handled().CaptureMouse(AsShared());
	}

	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		if (!CapturedButtons.Remove(Event.GetEffectingButton()))
		{
			return FReply::Handled();
		}
		if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			bDragging = false;
			if (bDraggingMarker && Owner.IsValid())
			{
				if (UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem())
				{
					FString Diagnostic;
					Subsystem->FinishPersonalMarkerDrag(bDidDrag, Diagnostic);
				}
				bDraggingMarker = false;
			}
			if (!bDidDrag && !(Event.IsControlDown() && TeleportAt(Geometry, Event)))
			{
				ActivatePoiAt(Geometry, Event);
			}
		}
		else if (Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			if (AcMapInteraction::ShouldPlacePersonalMarker(true, bRightClickPlacement,
				bRightClickMoved ? 10.0 : 0.0) && Owner.IsValid())
			{
				double EastWest = 0.0;
				double NorthSouth = 0.0;
				if (AcMapCoordinates::FromNormalized(RightClickNormalized,
					EastWest, NorthSouth))
				{
					// The menu offers what is under the pointer (a location, one of the player's markers), else the spot.
					FMattekarMapPoiFeature Under;
					FVector2D Normalized;
					double WorldPixels = 0.0;
					UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem();
					if (!Subsystem || !PointerToNormalized(Geometry, Event, Normalized, WorldPixels) ||
						WorldPixels <= 0.0 || !FindPoiAt(*Subsystem, CurrentTileLevel(), Normalized, WorldPixels, Under))
					{
						Under = FMattekarMapPoiFeature();
					}
					Owner->RequestContextMenu(EastWest, NorthSouth, Under, Event.GetScreenSpacePosition());
				}
			}
			bRightClickPlacement = false;
			bRightClickMoved = false;
		}
		if (CapturedButtons.IsEmpty() && Owner.IsValid())
		{
			if (UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem())
			{
				Subsystem->SetMapPointerGestureActive(false);
			}
		}
		return CapturedButtons.IsEmpty()
			? FReply::Handled().ReleaseMouseCapture()
			: FReply::Handled();
	}

	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		HoverLocal = UE::Slate::CastToVector2f(
			Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		bHasHoverLocal = true;
		UpdateCursorCoordinates(Geometry, Event);
		UpdatePoiHover(Geometry, Event);
		const FVector2f Current = HoverLocal;
		if (bRightClickPlacement)
		{
			if ((Current - RightClickPressPointer).SizeSquared() > 9.0f)
			{
				bRightClickMoved = true;
			}
			return FReply::Handled();
		}
		if ((!bDragging && !bDraggingMarker) || !Owner.IsValid())
		{
			return FReply::Handled();
		}
		if (bDraggingMarker && Owner.IsValid())
		{
			if ((Current - PressPointer).SizeSquared() > 9.0f) bDidDrag = true;
			if (bDidDrag)
			{
				FVector2D Normalized;
				double WorldPixels = 0.0;
				if (PointerToNormalized(Geometry, Event, Normalized, WorldPixels))
				{
					if (UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem())
					{
						Subsystem->PreviewPersonalMarkerDrag(Normalized);
					}
				}
			}
			UpdateCursorCoordinates(Geometry, Event);
			UpdatePoiHover(Geometry, Event);
			LastPointer = Current;
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}
		if (UAcMapModel* Model = Owner->GetMapModel())
		{
			const double WorldPixels =
				AcMapInteraction::WorldPixelsForZoom(Model->GetZoomLevel());
			const FVector2f Delta = Current - LastPointer;
			if ((Current - PressPointer).SizeSquared() > 9.0f) bDidDrag = true;
			FVector2D Center = Model->GetCenterNormalized();
			if (!Delta.IsNearlyZero())
			{
				Model->SetFollowPlayer(false);
			}
			Center.X -= Delta.X / WorldPixels;
			Center.Y += Delta.Y / WorldPixels;
			Model->SetCenterNormalized(Center);
		}
		UpdateCursorCoordinates(Geometry, Event);
		UpdatePoiHover(Geometry, Event);
		LastPointer = Current;
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled();
	}

	virtual void OnMouseLeave(const FPointerEvent&) override
	{
		bHasHoverLocal = false;
		bPoiHoverHeldUntilMove = false;
		if (Owner.IsValid())
		{
			if (UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem())
			{
				Subsystem->SetHoveredPoi(FString());
			}
			if (UAcMapModel* Model = Owner->GetMapModel())
			{
				Model->SetCursorCoordinates(false);
			}
		}
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry,
		const FPointerEvent& Event) override
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !Owner.IsValid())
		{
			return FReply::Unhandled();
		}
		UAcMapModel* Model = Owner->GetMapModel();
		if (Model == nullptr || !Model->IsReady()) return FReply::Unhandled();
		// Double-click flies to the clicked spot then zooms: it toggles to a fixed detail
		// level, and back out to an overview level, one gesture instead of many steps.
		const int32 OldLevel = Model->GetZoomLevel();
		const int32 NewLevel = OldLevel <= DoubleClickDetailLevel
			? DoubleClickOverviewLevel : DoubleClickDetailLevel;
		FVector2D Normalized;
		double WorldPixels = 0.0;
		const FVector2D NewCenter = PointerToNormalized(Geometry, Event, Normalized, WorldPixels)
			? Normalized : CurrentCenter();
		Model->SetFollowPlayer(false);
		Model->SetZoomLevel(NewLevel);
		Model->SetCenterNormalized(NewCenter);
		bPendingSurfaceFlyTo = true;
		HoverLocal = UE::Slate::CastToVector2f(
			Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		bHasHoverLocal = true;
		UpdateCursorCoordinates(Geometry, Event);
		UpdatePoiHover(Geometry, Event);
		return FReply::Handled();
	}

	virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		if (AcMapInteraction::ShouldYieldWheelToExternalPress(
			!CapturedButtons.IsEmpty(), Event.GetPressedButtons().Num()))
		{
			return FReply::Unhandled();
		}
		// A marker being dragged keeps the zoom it was grabbed at: its grab offset is measured at that scale.
		if (bDraggingMarker)
		{
			return FReply::Handled();
		}
		if (Owner.IsValid())
		{
			if (UAcMapModel* Model = Owner->GetMapModel())
			{
				const int32 OldLevel = Model->GetZoomLevel();
				const int32 NewLevel = FMath::Clamp(OldLevel -
					FMath::RoundToInt(Event.GetWheelDelta()),
					AcMapInteraction::MinimumZoomLevel, AcMapInteraction::MaximumZoomLevel);
				if (NewLevel != OldLevel)
				{
					ApplyCursorAnchoredZoom(Geometry, Event, NewLevel);
				}
				// Cache the RAW cursor (not the clamped zoom anchor) so animation-frame
				// hover/coordinate refresh tracks the true pointer, even in letterboxing.
				HoverLocal = UE::Slate::CastToVector2f(
					Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
				bHasHoverLocal = true;
				UpdateCursorCoordinates(Geometry, Event);
				UpdatePoiHover(Geometry, Event);
				Invalidate(EInvalidateWidgetReason::Paint);
			}
		}
		return FReply::Handled();
	}

	void ReleaseHover() { bPoiHoverHeldUntilMove = false; }
	bool IsViewMoving() const
	{
		const UAcMapModel* Model = Owner.IsValid() ? Owner->GetMapModel() : nullptr;
		return bAnimatingZoom || bPendingSurfaceFlyTo || (Model && Model->GetZoomLevel() != LastTargetZoom);
	}
	bool GetShownView(FVector2D& OutCenter, double& OutZoom) const
	{
		OutCenter = CurrentCenter();
		OutZoom = CurrentZoom();
		return bVisualInitialized;
	}

#if WITH_EDITOR
	FVector2D GetRightClickNormalizedForTesting() const
	{
		return RightClickNormalized;
	}
#endif

private:
	// Interpolated (visual) view accessors. Before the first tick seeds them they fall
	// back to the model so paint/hit-test are correct on the very first frame.
	double CurrentZoom() const
	{
		if (bVisualInitialized) return VisualZoom;
		const UAcMapModel* Model = Owner.IsValid() ? Owner->GetMapModel() : nullptr;
		return Model != nullptr ? static_cast<double>(Model->GetZoomLevel()) : 0.0;
	}
	FVector2D CurrentCenter() const
	{
		if (bVisualInitialized) return VisualCenter;
		const UAcMapModel* Model = Owner.IsValid() ? Owner->GetMapModel() : nullptr;
		return Model != nullptr ? Model->GetCenterNormalized() : FVector2D(0.5, 0.5);
	}
	double CurrentWorldPixels() const
	{
		return AcMapInteraction::WorldPixelsForZoomContinuous(CurrentZoom());
	}
	int32 CurrentTileLevel() const
	{
		return AcMapInteraction::TileLevelForZoom(FMath::RoundToInt(CurrentZoom()));
	}

	// Apply a cursor-anchored zoom to NewLevel: pin the world point under the cursor (both
	// the discrete model target and the animation anchor derive from the SAME point in the
	// CURRENT visual view). Anchoring to the current view -- not the clamped target -- is
	// what keeps the deepest levels from jumping when the solved center hits a world edge.
	void ApplyCursorAnchoredZoom(const FGeometry& Geometry, const FPointerEvent& Event,
		int32 NewLevel)
	{
		if (!Owner.IsValid()) return;
		UAcMapModel* Model = Owner->GetMapModel();
		if (Model == nullptr || !Model->IsReady() || NewLevel == Model->GetZoomLevel())
		{
			return;
		}
		if (Model->IsFollowingPlayer())
		{
			// Following: zoom about the player (the centre), and keep following.
			Model->SetZoomLevel(NewLevel);
			return;
		}
		const FVector2D SurfaceSize = Geometry.GetLocalSize();
		const double VisualWorld = CurrentWorldPixels();
		const FVector2D VisualOrigin = MapViewOrigin(CurrentCenter(), VisualWorld, SurfaceSize);
		// Clamp the cursor into the visible map so the anchored world point is valid even in
		// overview letterboxing or against a world edge.
		const FVector2D Pointer = MapZoomPointer(
			Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()), VisualOrigin,
			VisualWorld, SurfaceSize);
		const FVector2D AnchorWorld = AcMapInteraction::AnchorWorldForScreen(
			CurrentZoom(), CurrentCenter(), SurfaceSize, Pointer);
		const FVector2D NewCenter = AcMapInteraction::SolveCenterForAnchor(
			static_cast<double>(NewLevel), SurfaceSize, AnchorWorld, Pointer);
		Model->SetFollowPlayer(false);
		Model->SetZoomLevel(NewLevel);
		Model->SetCenterNormalized(NewCenter);
		// Hand the tick the identical anchor so the ease starts on the current view (no jump)
		// and lands exactly on the model target (no snap).
		PendingZoomCursor = FVector2f(static_cast<float>(Pointer.X),
			static_cast<float>(Pointer.Y));
		PendingAnchorWorld = AnchorWorld;
		bHasPendingZoomCursor = true;
	}

	// Snap the visual view onto the authoritative model target and stop animating. Called
	// when a pointer gesture begins so a drag/marker/placement always operates on a
	// stable, settled view instead of fighting an in-flight zoom animation.
	void SettleZoomAnimation()
	{
		bAnimatingZoom = false;
		bHasPendingZoomCursor = false;
		UAcMapModel* Model = Owner.IsValid() ? Owner->GetMapModel() : nullptr;
		if (Model != nullptr && Model->IsReady())
		{
			VisualZoom = static_cast<double>(Model->GetZoomLevel());
			VisualCenter = Model->GetCenterNormalized();
			LastTargetZoom = Model->GetZoomLevel();
			bVisualInitialized = true;
		}
	}

	// Returns true when it settled instantly (no delta), changing the view directly, so the
	// caller runs the unified feedback refresh. Returns false when it started an animation
	// (the animating branch marks the view changed itself).
	bool BeginZoomAnimation(FVector2D SurfaceSize, int32 TargetZoom, FVector2D TargetCenter,
		bool bFlyToRequested)
	{
		bFlyToZoomStarted = false;
		if (bHasPendingZoomCursor)
		{
			// Wheel: keep the exact world point under the cursor fixed throughout, using the
			// anchor captured in the current view (no start jump, no end snap, smooth clamp
			// at world edges).
			AnimMode = EMapZoomMode::CursorAnchored;
			AnimAnchorScreen = FVector2D(PendingZoomCursor.X, PendingZoomCursor.Y);
			AnimAnchorWorld = PendingAnchorWorld;
		}
		else if (bFlyToRequested)
		{
			// Cluster / POI activation / double-click: glide the pan to the target, then
			// overlap the zoom over the tail of the pan.
			AnimMode = EMapZoomMode::FlyTo;
			AnimStartCenter = VisualCenter;
		}
		else
		{
			// Keyboard / zoom buttons: zoom about the viewport center, re-deriving the
			// anchor from the live target each frame so a follow update is tracked, not
			// snapped.
			AnimMode = EMapZoomMode::CenterAnchored;
			AnimAnchorScreen = SurfaceSize * 0.5;
		}
		bHasPendingZoomCursor = false;
		AnimStartZoom = VisualZoom;
		AnimModelCenter = TargetCenter;
		// Animate while the zoom is off target, or (fly-to only) while the pan is off target.
		const bool bZoomFar = FMath::Abs(VisualZoom - static_cast<double>(TargetZoom)) >
			AcMapInteraction::ZoomSnapThreshold;
		const bool bCenterFar = AnimMode == EMapZoomMode::FlyTo &&
			!VisualCenter.Equals(TargetCenter, AcMapInteraction::CenterSnapThreshold);
		bAnimatingZoom = bZoomFar || bCenterFar;
		if (!bAnimatingZoom)
		{
			bFlyToZoomStarted = false;
			VisualZoom = static_cast<double>(TargetZoom);
			VisualCenter = TargetCenter;
		}
		return !bAnimatingZoom;
	}

	void RefreshHoverAndCoordinatesFromCache(const FGeometry& Geometry)
	{
		if (!bHasHoverLocal) return;
		const FVector2D Local(HoverLocal.X, HoverLocal.Y);
		const FVector2D SurfaceSize = Geometry.GetLocalSize();
		UpdateCursorCoordinatesLocal(Local, SurfaceSize);
		UpdatePoiHoverLocal(Local, SurfaceSize);
	}

	bool LocalToNormalized(FVector2D LocalPoint, FVector2D SurfaceSize,
		FVector2D& OutNormalized, double& OutWorldPixels) const
	{
		if (!Owner.IsValid()) return false;
		UAcMapModel* Model = Owner->GetMapModel();
		if (Model == nullptr || !Model->IsReady()) return false;
		OutWorldPixels = CurrentWorldPixels();
		const FVector2D Origin = MapViewOrigin(CurrentCenter(), OutWorldPixels, SurfaceSize);
		OutNormalized = FVector2D((Origin.X + LocalPoint.X) / OutWorldPixels,
			1.0 - (Origin.Y + LocalPoint.Y) / OutWorldPixels);
		return OutNormalized.X >= 0.0 && OutNormalized.X <= 1.0 &&
			OutNormalized.Y >= 0.0 && OutNormalized.Y <= 1.0;
	}

	bool PointerToNormalized(const FGeometry& Geometry, const FPointerEvent& Event,
		FVector2D& OutNormalized, double& OutWorldPixels) const
	{
		return LocalToNormalized(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()),
			Geometry.GetLocalSize(), OutNormalized, OutWorldPixels);
	}

	/**
	 * The location under the pointer: a pin or group within the symbol's hit radius first, else a
	 * region whose drawn name the pointer is over (#2569), the nearest when names overlap.
	 */
	bool FindPoiAt(const UMattekarMapSubsystem& Subsystem, int32 HitLevel, FVector2D Normalized,
		double WorldPixels, FMattekarMapPoiFeature& OutFeature) const
	{
		if (Subsystem.FindPoiFeatureAt(HitLevel, Normalized,
			AcMapInteraction::PoiHitTestPixelRadius(HitLevel) / WorldPixels,
			AcMapSymbolGrid::Strength(CurrentZoom()), 1.0 / WorldPixels, OutFeature))
		{
			return true;
		}
		// No region name is wider than this many pixels, so a label that could be under the pointer
		// has its centre within it.
		constexpr double LabelReachPixels = 320.0;
		const FVector2D Reach(LabelReachPixels / WorldPixels);
		TArray<FMattekarMapPoiFeature> Candidates;
		Subsystem.QueryPoiFeatures(HitLevel, FBox2D(Normalized - Reach, Normalized + Reach), Candidates);
		double BestDistanceSquared = TNumericLimits<double>::Max();
		bool bFound = false;
		for (const FMattekarMapPoiFeature& Candidate : Candidates)
		{
			if (Candidate.Category != TEXT("region"))
			{
				continue;
			}
			const FVector2D Offset = (Candidate.Normalized - Normalized) * WorldPixels;
			const FVector2D HalfSize = AcMapSurfaceLabels::MeasureRegionLabel(Candidate.Name, HitLevel) * 0.5;
			if (FMath::Abs(Offset.X) <= HalfSize.X && FMath::Abs(Offset.Y) <= HalfSize.Y &&
				Offset.SizeSquared() < BestDistanceSquared)
			{
				BestDistanceSquared = Offset.SizeSquared();
				OutFeature = Candidate;
				bFound = true;
			}
		}
		return bFound;
	}

	void UpdatePoiHoverLocal(FVector2D LocalPoint, FVector2D SurfaceSize)
	{
		if (!Owner.IsValid()) return;
		if (bPoiHoverHeldUntilMove)
		{
			// A region's name was clicked here (#2592): the view flies off under a still pointer, and
			// whatever lands under it is not hovered (no details line) until the pointer moves.
			if ((UE::Slate::CastToVector2f(LocalPoint) - PoiHoverHeldAt).SizeSquared() <= 1.0f)
			{
				return;
			}
			bPoiHoverHeldUntilMove = false;
		}
		UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem();
		UAcMapModel* Model = Owner->GetMapModel();
		if (Subsystem == nullptr || Model == nullptr) return;
		FVector2D Normalized;
		double WorldPixels = 0.0;
		const int32 HitLevel = CurrentTileLevel();
		FMattekarMapPoiFeature Feature;
		const bool bHit = LocalToNormalized(LocalPoint, SurfaceSize, Normalized, WorldPixels) &&
			WorldPixels > 0.0 &&
			FindPoiAt(*Subsystem, HitLevel, Normalized, WorldPixels, Feature);
		Subsystem->SetHoveredPoi(bHit ? Feature.Id : FString());
	}

	void UpdatePoiHover(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		UpdatePoiHoverLocal(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()),
			Geometry.GetLocalSize());
	}

	/** Dev helper (#4917): Ctrl+click teleports an admin character to the spot; false when it may not. */
	bool TeleportAt(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		UMattekarMapSubsystem* Subsystem = Owner.IsValid() ? Owner->GetMapSubsystem() : nullptr;
		FVector2D Normalized;
		double WorldPixels = 0.0;
		return Subsystem && Subsystem->IsTeleportAllowed() && PointerToNormalized(Geometry, Event, Normalized, WorldPixels) &&
			Subsystem->RequestTeleport(Normalized);
	}

	void ActivatePoiAt(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		if (!Owner.IsValid()) return;
		UMattekarMapSubsystem* Subsystem = Owner->GetMapSubsystem();
		UAcMapModel* Model = Owner->GetMapModel();
		if (Subsystem == nullptr || Model == nullptr) return;
		FVector2D Normalized;
		double WorldPixels = 0.0;
		const int32 HitLevel = CurrentTileLevel();
		FMattekarMapPoiFeature Feature;
		if (PointerToNormalized(Geometry, Event, Normalized, WorldPixels) &&
			WorldPixels > 0.0 &&
			FindPoiAt(*Subsystem, HitLevel, Normalized, WorldPixels, Feature))
		{
			if (Feature.Category == TEXT("region"))
			{
				bPoiHoverHeldUntilMove = true;
				PoiHoverHeldAt = UE::Slate::CastToVector2f(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
			}
			Subsystem->ActivatePoiFeature(Feature);
		}
		else
		{
			// A click on empty map lets go of the pinned location or marker.
			Subsystem->ClearPoiSelection();
		}
	}

	void UpdateCursorCoordinatesLocal(FVector2D LocalPoint, FVector2D SurfaceSize)
	{
		if (!Owner.IsValid()) return;
		UAcMapModel* Model = Owner->GetMapModel();
		if (Model == nullptr) return;
		if (!Model->IsReady())
		{
			Model->SetCursorCoordinates(false);
			return;
		}
		const double WorldPixels = CurrentWorldPixels();
		const FVector2D Origin = MapViewOrigin(CurrentCenter(), WorldPixels, SurfaceSize);
		const FVector2D Normalized((Origin.X + LocalPoint.X) / WorldPixels,
			1.0 - (Origin.Y + LocalPoint.Y) / WorldPixels);
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		const bool bValid = AcMapCoordinates::FromNormalized(
			Normalized, EastWest, NorthSouth);
		Model->SetCursorCoordinates(bValid, EastWest, NorthSouth);
	}

	void UpdateCursorCoordinates(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		UpdateCursorCoordinatesLocal(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()),
			Geometry.GetLocalSize());
	}

	TWeakObjectPtr<UAcMapSurface> Owner;
	FVector2f LastPointer = FVector2f::ZeroVector;
	FVector2f PressPointer = FVector2f::ZeroVector;
	bool bDragging = false;
	bool bDraggingMarker = false;
	bool bDidDrag = false;
	bool bRightClickPlacement = false;
	bool bRightClickMoved = false;
	FVector2f RightClickPressPointer = FVector2f::ZeroVector;
	FVector2D RightClickNormalized = FVector2D::ZeroVector;
	TSet<FKey> CapturedButtons;
	// Double-click zooms to this detail level, then toggles back out to the overview level.
	static constexpr int32 DoubleClickDetailLevel = 0;
	static constexpr int32 DoubleClickOverviewLevel = 5;

	enum class EMapZoomMode : uint8
	{
		CursorAnchored, // wheel / double-click: pin the world point under the cursor
		CenterAnchored, // keyboard / zoom buttons: zoom about the viewport center
		FlyTo,          // cluster activation: ease pan + zoom to the target together
	};

	// P7B animated zoom state. The model owns the authoritative discrete target; these
	// interpolate the visual view toward it per the active mode.
	bool bVisualInitialized = false;
	bool bAnimatingZoom = false;
	double VisualZoom = 0.0;
	FVector2D VisualCenter = FVector2D(0.5, 0.5);
	int32 LastTargetZoom = 0;
	EMapZoomMode AnimMode = EMapZoomMode::CursorAnchored;
	bool bFlyToZoomStarted = false;
	double AnimStartZoom = 0.0;
	FVector2D AnimAnchorScreen = FVector2D::ZeroVector;
	FVector2D AnimAnchorWorld = FVector2D::ZeroVector;
	FVector2D AnimStartCenter = FVector2D::ZeroVector;
	// Model center captured when the animation began; a later divergence means the center
	// moved externally (Follow/recenter) mid-ease.
	FVector2D AnimModelCenter = FVector2D::ZeroVector;
	bool bHasPendingZoomCursor = false;
	bool bPendingSurfaceFlyTo = false;
	FVector2f PendingZoomCursor = FVector2f::ZeroVector;
	FVector2D PendingAnchorWorld = FVector2D::ZeroVector;
	bool bHasHoverLocal = false;
	FVector2f HoverLocal = FVector2f::ZeroVector;
	// After a click on a region's name, no location is hovered until the pointer leaves this point.
	bool bPoiHoverHeldUntilMove = false;
	FVector2f PoiHoverHeldAt = FVector2f::ZeroVector;
};

UAcMapSurface::UAcMapSurface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bIsVolatile = true;
}

UMattekarMapSubsystem* UAcMapSurface::GetMapSubsystem() const
{
	if (MapSubsystem)
	{
		return MapSubsystem;
	}
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	return GameInstance != nullptr ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
}

UAcMapModel* UAcMapSurface::GetMapModel() const
{
	UMattekarMapSubsystem* Subsystem = GetMapSubsystem();
	return Subsystem != nullptr ? Subsystem->GetMapModel() : nullptr;
}

void UAcMapSurface::ResetPointerGesture()
{
	if (MapSlate.IsValid()) MapSlate->ResetPointerGesture();
}

bool UAcMapSurface::GetShownView(FVector2D& OutCenter, double& OutZoom) const
{
	return MapSlate && MapSlate->GetShownView(OutCenter, OutZoom);
}

bool UAcMapSurface::IsViewMoving() const
{
	return MapSlate && MapSlate->IsViewMoving();
}

void UAcMapSurface::ReleaseHover()
{
	if (MapSlate)
	{
		MapSlate->ReleaseHover();
	}
}

void UAcMapSurface::RequestContextMenu(double EastWest, double NorthSouth, const FMattekarMapPoiFeature& Under,
	const FVector2D& ScreenPosition)
{
	if (ContextMenuRequested.IsBound())
	{
		ContextMenuRequested.Execute(EastWest, NorthSouth, Under, ScreenPosition);
		return;
	}
	if (UMattekarMapSubsystem* Subsystem = GetMapSubsystem())
	{
		FString Id;
		FString Diagnostic;
		Subsystem->CreatePersonalMarkerAtCoordinates(EastWest, NorthSouth, TEXT("Marker"), FString(),
			TEXT("pin"), TEXT("gold"), Id, Diagnostic);
	}
}

#if WITH_EDITOR
bool UAcMapSurface::RunPointerAcceptanceProbe(FString& OutResult)
{
	OutResult.Reset();
	UMattekarMapSubsystem* Subsystem = GetMapSubsystem();
	UAcMapModel* Model = GetMapModel();
	if (!MapSlate.IsValid() || Subsystem == nullptr || Model == nullptr)
	{
		OutResult = TEXT("not_ready: map surface is unavailable");
		return false;
	}
	const FGeometry Geometry = MapSlate->GetCachedGeometry();
	const FVector2D Size = Geometry.GetLocalSize();
	if (Size.X < 100.0 || Size.Y < 100.0)
	{
		OutResult = TEXT("not_ready: map surface has no arranged geometry");
		return false;
	}

	const int32 PriorLevel = Model->GetZoomLevel();
	const FVector2D PriorCenter = Model->GetCenterNormalized();
	// Level 0 retains individual personal features; overview levels cluster them
	// and therefore cannot exercise the marker-drag path by stable marker ID.
	Model->SetZoomLevel(0);
	const int32 BaselineCount = Subsystem->GetPersonalMarkerCount();
	// The level-8 overview is 128 px and may be letterboxed inside a much larger
	// surface. Its center always maps to the model center and therefore to a
	// valid world coordinate; arbitrary surface percentages may land in padding.
	const FVector2D PressLocal(Size.X * 0.5, Size.Y * 0.5);
	const FVector2D PressScreen = Geometry.LocalToAbsolute(PressLocal);
	TSet<FKey> RightPressed{EKeys::RightMouseButton};
	const FPointerEvent RightDownEvent(0, PressScreen, PressScreen, RightPressed,
		EKeys::RightMouseButton, 0.0f, FModifierKeysState());
	// The right click asks for the context menu at its spot (the window's, set aside while the probe listens).
	const FAcMapContextMenuRequest PriorRequest = ContextMenuRequested;
	bool bContextRequested = false;
	double RequestedEastWest = 0.0;
	double RequestedNorthSouth = 0.0;
	ContextMenuRequested.BindLambda([&](double EastWest, double NorthSouth, const FMattekarMapPoiFeature&, const FVector2D&)
	{
		bContextRequested = true;
		RequestedEastWest = EastWest;
		RequestedNorthSouth = NorthSouth;
	});
	const FReply RightDownReply = MapSlate->OnMouseButtonDown(Geometry, RightDownEvent);
	const FPointerEvent RightUpEvent(0, PressScreen, PressScreen, TSet<FKey>(),
		EKeys::RightMouseButton, 0.0f, FModifierKeysState());
	const FReply RightUpReply = MapSlate->OnMouseButtonUp(Geometry, RightUpEvent);
	ContextMenuRequested = PriorRequest;
	// The menu's "Add marker here" places one on that spot: the drag below moves it.
	FAcMapMarkerRecord Created;
	FString CreatedId;
	FString CreateDiagnostic;
	const bool bCreated = bContextRequested && Subsystem->CreatePersonalMarkerAtCoordinates(RequestedEastWest,
		RequestedNorthSouth, TEXT("Marker"), FString(), TEXT("pin"), TEXT("gold"), CreatedId, CreateDiagnostic) &&
		Subsystem->GetPersonalMarkerCount() == BaselineCount + 1 && Subsystem->GetPersonalMarker(CreatedId, Created);
	const bool bExactPlacement = bCreated && Created.Normalized.Equals(
		MapSlate->GetRightClickNormalizedForTesting(), 1.0e-6);

	bool bMoved = false;
	bool bLeftCaptureRequested = false;
	bool bLeftReleaseRequested = false;
	if (bCreated)
	{
		TSet<FKey> LeftPressed{EKeys::LeftMouseButton};
		const FPointerEvent LeftDownEvent(0, PressScreen, PressScreen, LeftPressed,
			EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		const FReply LeftDownReply = MapSlate->OnMouseButtonDown(Geometry, LeftDownEvent);
		bLeftCaptureRequested = LeftDownReply.GetMouseCaptor() == MapSlate;
		const FVector2D MoveLocal = PressLocal + FVector2D(16.0, -12.0);
		const FVector2D MoveScreen = Geometry.LocalToAbsolute(MoveLocal);
		const FPointerEvent MoveEvent(0, MoveScreen, PressScreen, LeftPressed,
			EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		MapSlate->OnMouseMove(Geometry, MoveEvent);
		const FPointerEvent LeftUpEvent(0, MoveScreen, MoveScreen, TSet<FKey>(),
			EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		const FReply LeftUpReply = MapSlate->OnMouseButtonUp(Geometry, LeftUpEvent);
		bLeftReleaseRequested = LeftUpReply.ShouldReleaseMouse();
		FAcMapMarkerRecord Moved;
		bMoved = Subsystem->GetPersonalMarker(Created.Id, Moved) &&
			!Moved.Normalized.Equals(Created.Normalized, 1.0e-6);
	}

	const FPointerEvent CaptureLostDownEvent(0, PressScreen, PressScreen, RightPressed,
		EKeys::RightMouseButton, 0.0f, FModifierKeysState());
	const bool bCaptureLostArmed =
		MapSlate->OnMouseButtonDown(Geometry, CaptureLostDownEvent).GetMouseCaptor() == MapSlate;
	MapSlate->OnMouseCaptureLost(FCaptureLostEvent());
	const bool bCaptureLostCancelled = bCaptureLostArmed &&
		!Subsystem->IsMapPointerGestureActive() &&
		Subsystem->GetPersonalMarkerCount() == BaselineCount + (bCreated ? 1 : 0);

	FString CleanupDiagnostic;
	const bool bDeleted = bCreated &&
		Subsystem->DeletePersonalMarker(Created.Id, CleanupDiagnostic);
	const bool bCountRestored = Subsystem->GetPersonalMarkerCount() == BaselineCount;
	Model->SetZoomLevel(PriorLevel);
	Model->SetCenterNormalized(PriorCenter);
	const bool bPassed = RightDownReply.GetMouseCaptor() == MapSlate &&
		RightUpReply.ShouldReleaseMouse() && bCreated && bExactPlacement &&
		bLeftCaptureRequested && bCaptureLostCancelled &&
		bLeftReleaseRequested && bMoved && bDeleted && bCountRestored &&
		!Subsystem->IsMapPointerGestureActive();
	OutResult = FString::Printf(
		TEXT("slate_right=%d exact=%d capture=%d/%d release=%d/%d lost=%d drag=%d delete=%d count=%d gesture_clear=%d"),
		bCreated ? 1 : 0, bExactPlacement ? 1 : 0,
		RightDownReply.GetMouseCaptor() == MapSlate ? 1 : 0,
		bLeftCaptureRequested ? 1 : 0, RightUpReply.ShouldReleaseMouse() ? 1 : 0,
		bLeftReleaseRequested ? 1 : 0, bCaptureLostCancelled ? 1 : 0,
		bMoved ? 1 : 0, bDeleted ? 1 : 0, bCountRestored ? 1 : 0,
		!Subsystem->IsMapPointerGestureActive() ? 1 : 0);
	return bPassed;
}
#endif

void UAcMapSurface::ReleaseSlateResources(bool bReleaseChildren)
{
	ResetPointerGesture();
	Super::ReleaseSlateResources(bReleaseChildren);
	MapSlate.Reset();
}

void UAcMapSurface::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	if (MapSlate.IsValid()) MapSlate->Invalidate(EInvalidateWidgetReason::Paint);
}

TSharedRef<SWidget> UAcMapSurface::RebuildWidget()
{
	if (!IsDesignTime())
	{
		AcMapAtlas::LoadArt(AtlasArt);
	}
	MapSlate = SNew(SAcMapSurface).Owner(this);
	return MapSlate.ToSharedRef();
}

bool RunMattekarMapSurfaceProof(FString& OutResult)
{
	if (AcMapInteraction::TileLevelForZoom(-2) != 0 ||
		!FMath::IsNearlyEqual(AcMapInteraction::TilePixelsForZoom(-2), 1024.0) ||
		!FMath::IsNearlyEqual(AcMapInteraction::WorldPixelsForZoom(-2), 262144.0))
	{
		OutResult = TEXT("surface detail zoom contract failed");
		return false;
	}
	const FVector2D EdgeOrigin = MapViewOrigin(FVector2D(1.0, 0.0),
		1024.0, FVector2D(800.0, 600.0));
	const FVector2D MarginOrigin = MapViewOrigin(FVector2D::ZeroVector,
		512.0, FVector2D(800.0, 600.0));
	if (!EdgeOrigin.Equals(FVector2D(624.0, 724.0)) ||
		!MarginOrigin.Equals(FVector2D(-400.0, 212.0)))
	{
		OutResult = TEXT("surface viewport origin contract failed");
		return false;
	}
	for (int32 Level = 0; Level < 8; ++Level)
	{
		const int32 TileCount = 1 << (8 - Level);
		if (TileCount < 2 || TileCount * (1 << Level) != 256 ||
			MapDisplayToSouthY(TileCount, 0) != TileCount - 1 ||
			MapDisplayToSouthY(TileCount, TileCount - 1) != 0)
		{
			OutResult = FString::Printf(TEXT("surface hierarchy failed at level %d"), Level);
			return false;
		}
		const FBox2f West = MapAncestorUv(Level, 0, 0, Level + 1);
		const FBox2f East = MapAncestorUv(Level, 1, 0, Level + 1);
		const FBox2f South = MapAncestorUv(Level, 0, 0, Level + 1);
		const FBox2f North = MapAncestorUv(Level, 0, 1, Level + 1);
		const double FirstTileEnd = AcMapInteraction::TileDisplayPixels + MapTileOverlap;
		const double SecondTileStart = AcMapInteraction::TileDisplayPixels;
		if (!FMath::IsNearlyEqual(West.Max.X, East.Min.X) ||
			!FMath::IsNearlyEqual(North.Max.Y, South.Min.Y) ||
			FirstTileEnd < SecondTileStart)
		{
			OutResult = FString::Printf(TEXT("surface seam contract failed at level %d"), Level);
			return false;
		}
	}
	OutResult = TEXT("surface_tile_levels=9 display_zoom_levels=11 ancestor_edges=16 "
		"overlap_px=0.25 relaxed_edges=1 movable_margins=1 north_up=1");
	return true;
}

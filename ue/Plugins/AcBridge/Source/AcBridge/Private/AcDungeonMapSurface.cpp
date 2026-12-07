#include "AcDungeonMapSurface.h"

#include "AcBridgeLog.h"
#include "AcDungeonMap.h"
#include "AcDungeonMapInk.h"
#include "AcDungeonMapService.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Types/SlateVector2.h"
#include "Widgets/SLeafWidget.h"

#include <initializer_list>

/** The zoom steps, in layout units per metre (a 10 m room is 20 to 240 units across). */
static constexpr float GDungeonZoomSteps[] = { 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f, 24.0f };
static constexpr int32 GDungeonZoomStepCount = UE_ARRAY_COUNT(GDungeonZoomSteps);

/** How far the page's edge darkens in, as a share of its shorter side (the fallback while the edge layer is missing). */
static constexpr float GPageEdgeShare = 0.07f;
/** The vellum layers: the fibre tile's size and strength, the aged edge's fixed corner size and strength. */
static constexpr float GPaperFibreTile = 512.0f;
static constexpr float GPaperFibreStrength = 0.22f;
static constexpr float GPaperEdgeImage = 400.0f;
static constexpr float GPaperEdgeMargin = 0.25f;
static constexpr float GPaperEdgeStrength = 0.75f;
/** Each EAcDungeonPageArt's texture. */
static const TCHAR* GPageArtPaths[] = {
	TEXT("/Game/Mattekar/UI/MapVellum/T_MapVellum_Fibre.T_MapVellum_Fibre"),
	TEXT("/Game/Mattekar/UI/MapVellum/T_MapVellum_Edge.T_MapVellum_Edge"),
	TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_RoseInk.T_MapOrnament_RoseInk"),
	TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_RoseFill.T_MapOrnament_RoseFill"),
	TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_BannerInk.T_MapOrnament_BannerInk"),
	TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_BannerFill.T_MapOrnament_BannerFill"),
};
static_assert(UE_ARRAY_COUNT(GPageArtPaths) == static_cast<int32>(EAcDungeonPageArt::Count), "a path per page layer");

/**
 * The ornaments (the user's approved concept of 2026-11-26): a compass rose in the page's lower-right corner and a
 * ribbon banner in its lower-left carrying the dungeon's name, the level under it. Sizes in layout units; the
 * banner's measurements are shares of its art (art-lab build_map_ornaments.py: its straight band, its curled ends).
 */
static constexpr float GOrnamentMargin = 18.0f;
static constexpr float GRoseAspect = 268.0f / 256.0f;
static constexpr float GBannerAspect = 1024.0f / 187.0f;
static constexpr float GBannerHeight = 100.0f;
static constexpr float GBannerEndShare = 0.20f;
/** Where the band's straight part starts and ends (a share of the art's width from each side): the title's room. */
static constexpr float GBannerBandInset = 0.15f;
static constexpr float GBannerBandTop = 0.123f;
static constexpr float GBannerBandBottom = 0.631f;
static constexpr float GBannerTextPadding = 18.0f;
/** Below these page sizes an ornament would crowd the plan, so it is left out. */
static constexpr float GRoseMinimumPage = 420.0f;
static constexpr float GBannerMinimumPage = 300.0f;

class SAcDungeonMapSurface final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcDungeonMapSurface) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UAcDungeonMapSurface>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		ForceVolatile(true); // the player moves every frame
		SetAccessibleBehavior(EAccessibleBehavior::Custom, TAttribute<FText>(NSLOCTEXT("MattekarMap", "DungeonMapSurface", "Dungeon map")));
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(200.0, 200.0);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		UAcDungeonMapSurface* Surface = Owner.Get();
		FAcDungeonMapView View;
		if (!Surface || !Surface->GetView(View) || !View.Area.IsValid() || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		Surface->AdvanceRevealFade(View, Args.GetCurrentTime());
		const FAcDungeonRevealFade& Fade = Surface->GetRevealFade();
		const auto Faded = [](const FColor& Color, float Alpha) { return FAcDungeonRevealFade::FadeColor(Color, Alpha); };
		const FAcDungeonMapArea& Area = *View.Area;
		const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
		const FVector2f Size = UE::Slate::CastToVector2f(AllottedGeometry.GetLocalSize());
		const FVector2f Middle = Size * 0.5f;
		const float Scale = Surface->GetPixelsPerMetre();
		const FVector2f Center = Surface->GetCenter(View);
		const int32 Shown = Surface->GetShownLevel();
		auto ToScreen = [&](const FVector2f& Point)
		{
			return Middle + FVector2f(Point.X - Center.X, Center.Y - Point.Y) * Scale; // north up
		};
		const FBox2f Visible(Center - Middle / Scale - FVector2f(2.0f), Center + Middle / Scale + FVector2f(2.0f));
		auto IsVisited = [&View](uint16 Cell)
		{
			return View.bRevealAll || (View.Visited && View.Visited->Contains(Cell));
		};
		auto IsGlimpsed = [&View](uint16 Cell)
		{
			return View.Glimpsed && View.Glimpsed->Contains(Cell);
		};

		const FSlateRenderTransform& Transform = AllottedGeometry.GetAccumulatedRenderTransform();
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
			*FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")));
		PaintPage(*Surface, AllottedGeometry, Size, Opacity, OutDrawElements, LayerId, Handle);

		using AcTextStyle::EAcPaletteRole;
		auto Ink = [Opacity](EAcPaletteRole Role, float Alpha) { return AcTextStyle::Color(Role, Alpha * Opacity).ToFColor(true); };
		const FColor Wash = Ink(EAcPaletteRole::DocumentRule, 0.26f);
		const FColor RampWash = Ink(EAcPaletteRole::DocumentRule, 0.10f);
		const FColor NeighbourWash = Ink(EAcPaletteRole::DocumentRule, 0.06f);
		const FColor WallInk = Ink(EAcPaletteRole::DocumentInk, 0.92f);
		const FColor HatchInk = Ink(EAcPaletteRole::DocumentInk, 0.50f);
		const FColor Pencil = Ink(EAcPaletteRole::DocumentInkMuted, 0.70f);
		const FColor NeighbourPencil = Ink(EAcPaletteRole::DocumentInkMuted, 0.30f);
		// Line weights follow the zoom a little, so a close view reads as drawn and a far one stays crisp.
		const float WallWidth = FMath::Clamp(Scale * 0.2f, 1.4f, 2.6f);
		const float HatchSpacing = FMath::Clamp(Scale * 0.6f, 3.0f, 9.0f);

		FAcDungeonMapInk Floors;
		FAcDungeonMapInk Lines;
		TArray<FVector2f> Screen;
		TArray<FAcDungeonMapSegment> Segments;
		// The neighbours first, then the shown level over them.
		for (const bool bShownPass : { false, true })
		{
			for (const FAcDungeonMapFloor& Floor : Area.Floors)
			{
				const int32 Distance = FMath::Abs(Floor.Level - Shown);
				if ((bShownPass ? Distance != 0 : Distance != 1) || !IsVisited(Floor.Cell) ||
					!Visible.Intersect(FBox2f(Floor.Points)))
				{
					continue;
				}
				Screen.Reset();
				for (const FVector2f& Point : Floor.Points)
				{
					Screen.Add(ToScreen(Point));
				}
				const float Reveal = Fade.GetAlpha(Floor.Cell).Alpha;
				Floors.AddConvex(Transform, Screen, Faded(!bShownPass ? NeighbourWash : Floor.bRamp ? RampWash : Wash, Reveal));
				if (bShownPass && Floor.bRamp)
				{
					// A ramp or stair run: fine strokes across it, as a drawn stair.
					Segments.Reset();
					AcDungeonMap::HatchConvex(Screen, HatchSpacing, Segments);
					for (const FAcDungeonMapSegment& Stroke : Segments)
					{
						Lines.AddStroke(Transform, Stroke.A, Stroke.B, 0.8f, Faded(HatchInk, Reveal));
					}
				}
			}
			for (const FAcDungeonMapWall& Wall : Area.Walls)
			{
				const int32 Distance = FMath::Abs(Wall.Level - Shown);
				const bool bVisited = IsVisited(Wall.Cell);
				if ((bShownPass ? Distance != 0 : Distance != 1) || (!bVisited && !IsGlimpsed(Wall.Cell)) ||
					!Visible.Intersect(FBox2f(Wall.A.ComponentMin(Wall.B), Wall.A.ComponentMax(Wall.B))))
				{
					continue;
				}
				const FVector2f A = ToScreen(Wall.A);
				const FVector2f B = ToScreen(Wall.B);
				const FAcDungeonRevealAlpha Reveal = Fade.GetAlpha(Wall.Cell);
				if (!bShownPass)
				{
					Lines.AddStroke(Transform, A, B, 1.0f, Faded(NeighbourPencil, Reveal.Alpha)); // the level above or below, in pencil
					continue;
				}
				if (bVisited)
				{
					Lines.AddStroke(Transform, A, B, WallWidth, Faded(WallInk, Reveal.Alpha));
				}
				if (!bVisited || (Reveal.bWasGlimpsed && Reveal.Alpha < 1.0f))
				{
					// Glimpsed through a doorway: a dashed pencil outline, no wash (fading out under a visit's ink).
					const float DashAlpha = bVisited ? 1.0f - Reveal.Alpha : Reveal.Alpha;
					Segments.Reset();
					AcDungeonMap::DashSegment(A, B, 5.0f, 3.5f, Segments);
					for (const FAcDungeonMapSegment& Dash : Segments)
					{
						Lines.AddStroke(Transform, Dash.A, Dash.B, 1.1f, Faded(Pencil, DashAlpha));
					}
				}
			}
		}
		PaintDrops(Area, View, Fade, Shown, ToScreen, Visible, Transform, Scale, Ink(EAcPaletteRole::DocumentRule, 0.16f), HatchInk,
			WallInk, Floors, Lines);
		PaintDoors(Area, View, Fade, Shown, ToScreen, Visible, Transform, Scale, WallInk,
			AcTextStyle::Color(EAcPaletteRole::DocumentGround, Opacity).ToFColor(true), Lines);
		PaintLandmarks(Area, View, Fade, Shown, ToScreen, Visible, Transform, Scale, WallInk,
			AcTextStyle::Color(EAcPaletteRole::DocumentGround, Opacity).ToFColor(true), Lines);
		Floors.Draw(OutDrawElements, LayerId + 3, Handle);
		Lines.Draw(OutDrawElements, LayerId + 4, Handle);
		PaintOrnaments(*Surface, AllottedGeometry, Size, Opacity, Shown, Area.LevelHeights.Num(), OutDrawElements, LayerId + 5);
		Surface->PaintMarkers(View, Shown, Middle, Center, Scale, Opacity, AllottedGeometry, OutDrawElements, LayerId + 6);
		Surface->PaintLandmarkLabel(View, Middle, Center, Scale, Opacity, AllottedGeometry, OutDrawElements, LayerId + 6);
		PaintPlayer(View, ToScreen, Shown, Opacity, AllottedGeometry, OutDrawElements, LayerId + 10, Handle);
		return LayerId + 12;
	}

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		UAcDungeonMapSurface* Surface = Owner.Get();
		const FKey Button = MouseEvent.GetEffectingButton();
		if (!Surface || (Button != EKeys::LeftMouseButton && Button != EKeys::RightMouseButton) || bDragging || bRightPressed)
		{
			return FReply::Handled();
		}
		const FVector2f Local = UE::Slate::CastToVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		PressLocal = Local;
		bMoved = false;
		LastPointer = UE::Slate::CastToVector2f(MouseEvent.GetScreenSpacePosition());
		if (Button == EKeys::RightMouseButton)
		{
			bRightPressed = true;
		}
		else
		{
			bDragging = true;
			PressedMarkerId = Surface->FindMarkerAt(Local, UE::Slate::CastToVector2f(MyGeometry.GetLocalSize()));
		}
		return FReply::Handled().CaptureMouse(SharedThis(this)); // never the keyboard (ADR 0046 section 6)
	}

	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		UAcDungeonMapSurface* Surface = Owner.Get();
		const FVector2f Size = UE::Slate::CastToVector2f(MyGeometry.GetLocalSize());
		const FVector2f Local = UE::Slate::CastToVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		if (bRightPressed && MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			bRightPressed = false;
			if (Surface && !bMoved)
			{
				Surface->RequestContextMenu(Local, Size, MouseEvent.GetScreenSpacePosition());
			}
			if (Surface)
			{
				HoverAfterRelease(*Surface, MyGeometry, MouseEvent);
			}
			return FReply::Handled().ReleaseMouseCapture();
		}
		if (bDragging && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			bDragging = false;
			if (Surface)
			{
				if (Surface->IsDraggingMarker())
				{
					Surface->FinishMarkerDrag(true);
				}
				else if (!bMoved)
				{
					Surface->RequestSelectMarker(PressedMarkerId); // a click on empty page lets go
				}
			}
			PressedMarkerId.Reset();
			if (Surface)
			{
				HoverAfterRelease(*Surface, MyGeometry, MouseEvent);
			}
			return FReply::Handled().ReleaseMouseCapture();
		}
		return FReply::Handled();
	}

	/** A captured press ended: what is under the pointer now is hovered, or nothing if it let go off the page. */
	static void HoverAfterRelease(UAcDungeonMapSurface& Surface, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MyGeometry.IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
		{
			Surface.HoverAt(UE::Slate::CastToVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())),
				UE::Slate::CastToVector2f(MyGeometry.GetLocalSize()));
		}
		else
		{
			Surface.ClearHover();
		}
	}

	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		UAcDungeonMapSurface* Surface = Owner.Get();
		const FVector2f Size = UE::Slate::CastToVector2f(MyGeometry.GetLocalSize());
		const FVector2f Local = UE::Slate::CastToVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		if (!Surface)
		{
			return FReply::Unhandled();
		}
		if (!bDragging && !bRightPressed) // a lost capture clears both (OnMouseCaptureLost), as the Dereth surface's do
		{
			Surface->HoverAt(Local, Size);
			return FReply::Unhandled();
		}
		Surface->MoveHoverPointer(Local, Size); // the tick tests it again as the page pans under it
		bMoved |= FVector2f::Distance(Local, PressLocal) > DragThreshold;
		if (!bDragging || !bMoved)
		{
			return FReply::Handled();
		}
		if (!PressedMarkerId.IsEmpty())
		{
			if (!Surface->IsDraggingMarker())
			{
				Surface->BeginMarkerDrag(PressedMarkerId, PressLocal, Size);
			}
			Surface->PreviewMarkerDrag(Local, Size);
			return FReply::Handled();
		}
		const FVector2f Pointer = UE::Slate::CastToVector2f(MouseEvent.GetScreenSpacePosition());
		const float LayoutScale = MyGeometry.Scale > 0.0f ? MyGeometry.Scale : 1.0f;
		Surface->PanBy((Pointer - LastPointer) / LayoutScale);
		LastPointer = Pointer;
		return FReply::Handled();
	}

	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override
	{
		if (UAcDungeonMapSurface* Surface = Owner.Get(); Surface && !bDragging)
		{
			Surface->ClearHover(); // the pointer left: nothing is hovered
		}
	}

	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override
	{
		// A lost capture cancels: a dragged marker goes back, a held right click places nothing.
		if (UAcDungeonMapSurface* Surface = Owner.Get(); Surface && Surface->IsDraggingMarker())
		{
			Surface->FinishMarkerDrag(false);
		}
		bDragging = false;
		bRightPressed = false;
		PressedMarkerId.Reset();
	}

	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		// A marker being dragged keeps the zoom it was grabbed at: its grab offset is measured at that scale.
		if (UAcDungeonMapSurface* Surface = Owner.Get(); Surface && !Surface->IsDraggingMarker())
		{
			const FVector2f Local = UE::Slate::CastToVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
			const FVector2f Middle = UE::Slate::CastToVector2f(MyGeometry.GetLocalSize()) * 0.5f;
			Surface->ZoomAbout(MouseEvent.GetWheelDelta() > 0.0f ? 1 : -1, Local - Middle);
		}
		return FReply::Handled();
	}

private:
	/**
	 * ADR 0058's lookdev (the user's call of 2026-11-26): the dungeon is drawn as a cartographer's sketch on a vellum
	 * page (ADR 0046 section 3's document surface: a map is a document), the page darkening a little toward its
	 * edge and ruled at it. The window's chrome around it stays dark.
	 */
	void PaintPage(const UAcDungeonMapSurface& Surface, const FGeometry& Geometry, const FVector2f& Size, float Opacity,
		FSlateWindowElementList& OutDrawElements, int32 Layer, const FSlateResourceHandle& Handle) const
	{
		using AcTextStyle::EAcPaletteRole;
		const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
		FAcDungeonMapInk Page;
		const FVector2f Corners[] = { FVector2f(0.0f, 0.0f), FVector2f(Size.X, 0.0f), Size, FVector2f(0.0f, Size.Y) };
		Page.AddConvex(Transform, Corners, AcTextStyle::Color(EAcPaletteRole::DocumentGround, Opacity).ToFColor(true));
		Page.Draw(OutDrawElements, Layer, Handle);
		Page = FAcDungeonMapInk();
		// The vellum: its fibre tiled over the page and its aged edge stretched round it with fixed corners, both
		// white-on-alpha layers in the theme's rule colour (so High Contrast and a theme keep the page's colours).
		const FLinearColor Rule = AcTextStyle::Color(EAcPaletteRole::DocumentRule, 1.0f);
		if (UTexture2D* Fibre = Surface.GetPageArt(EAcDungeonPageArt::PaperFibre))
		{
			FibreBrush.SetResourceObject(Fibre);
			FibreBrush.DrawAs = ESlateBrushDrawType::Image;
			FibreBrush.Tiling = ESlateBrushTileType::Both;
			FibreBrush.ImageSize = FVector2D(GPaperFibreTile, GPaperFibreTile);
			FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, Geometry.ToPaintGeometry(), &FibreBrush,
				ESlateDrawEffect::None, Rule.CopyWithNewOpacity(GPaperFibreStrength * Opacity));
		}
		if (UTexture2D* Edge = Surface.GetPageArt(EAcDungeonPageArt::PaperEdge))
		{
			EdgeBrush.SetResourceObject(Edge);
			EdgeBrush.DrawAs = ESlateBrushDrawType::Box;
			EdgeBrush.Margin = FMargin(GPaperEdgeMargin);
			EdgeBrush.ImageSize = FVector2D(GPaperEdgeImage, GPaperEdgeImage);
			FLinearColor Aged = Rule * 0.8f;
			Aged.A = GPaperEdgeStrength * Opacity;
			FSlateDrawElement::MakeBox(OutDrawElements, Layer + 2, Geometry.ToPaintGeometry(), &EdgeBrush,
				ESlateDrawEffect::None, Aged);
		}
		else
		{
			PaintEdgeShade(Size, Opacity, Transform, Page);
		}
		const FColor RuleLine = AcTextStyle::Color(EAcPaletteRole::DocumentRule, 0.8f * Opacity).ToFColor(true);
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const FVector2f Inset(Side == 0 || Side == 3 ? 1.0f : -1.0f, Side < 2 ? 1.0f : -1.0f);
			const FVector2f NextInset((Side + 1) % 4 == 0 || (Side + 1) % 4 == 3 ? 1.0f : -1.0f, (Side + 1) % 4 < 2 ? 1.0f : -1.0f);
			Page.AddStroke(Transform, Corners[Side] + Inset, Corners[(Side + 1) % 4] + NextInset, 1.0f, RuleLine);
		}
		Page.Draw(OutDrawElements, Layer + 2, Handle);
	}

	/** The page's edge as a plain shade, while the aged-edge layer has not loaded. */
	static void PaintEdgeShade(const FVector2f& Size, float Opacity, const FSlateRenderTransform& Transform, FAcDungeonMapInk& Page)
	{
		using AcTextStyle::EAcPaletteRole;
		const FVector2f Corners[] = { FVector2f(0.0f, 0.0f), FVector2f(Size.X, 0.0f), Size, FVector2f(0.0f, Size.Y) };
		// A band along each side fading inward from the rule colour.
		const float Band = FMath::Min(Size.X, Size.Y) * GPageEdgeShare;
		const FVector2f Inner[] = { FVector2f(Band, Band), FVector2f(Size.X - Band, Band), Size - FVector2f(Band),
			FVector2f(Band, Size.Y - Band) };
		const FColor Shade = AcTextStyle::Color(EAcPaletteRole::DocumentRule, 0.22f * Opacity).ToFColor(true);
		FColor Clear = Shade;
		Clear.A = 0;
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const int32 Next = (Side + 1) % 4;
			const SlateIndex First = static_cast<SlateIndex>(Page.Vertices.Num());
			for (const TPair<FVector2f, FColor>& Corner : { TPair<FVector2f, FColor>(Corners[Side], Shade),
				TPair<FVector2f, FColor>(Corners[Next], Shade), TPair<FVector2f, FColor>(Inner[Next], Clear),
				TPair<FVector2f, FColor>(Inner[Side], Clear) })
			{
				Page.Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Corner.Key,
					FVector2f::ZeroVector, Corner.Value));
			}
			Page.Indices.Append({ First, static_cast<SlateIndex>(First + 1), static_cast<SlateIndex>(First + 2),
				First, static_cast<SlateIndex>(First + 2), static_cast<SlateIndex>(First + 3) });
		}
	}

	/**
	 * ADR 0058 section 6's pits: a drop (a hole in the level shown, beside floor one can stand on) as a drawn plan marks
	 * one, a darker wash cross-hatched in ink inside an ink outline, where its room is known.
	 */
	template <typename ToScreenType>
	static void PaintDrops(const FAcDungeonMapArea& Area, const FAcDungeonMapView& View, const FAcDungeonRevealFade& Fade, int32 Shown,
		const ToScreenType& ToScreen, const FBox2f& Visible, const FSlateRenderTransform& Transform, float Scale, const FColor& Wash,
		const FColor& Hatch, const FColor& Ink, FAcDungeonMapInk& Floors, FAcDungeonMapInk& Lines)
	{
		const float Spacing = FMath::Clamp(Scale * 0.7f, 4.0f, 9.0f);
		TArray<FVector2f> Screen;
		TArray<FAcDungeonMapSegment> Strokes;
		for (const FAcDungeonMapShaft& Shaft : Area.Shafts)
		{
			if (!Shaft.bDrop || Shaft.Level != Shown || Shaft.Points.Num() < 3 || !Visible.Intersect(FBox2f(Shaft.Points)) ||
				!AcDungeonMap::IsDoorInKnownRoom(Area, Shaft.UpperCell, View.Visited, View.Glimpsed, View.bRevealAll))
			{
				continue;
			}
			Screen.Reset();
			for (const FVector2f& Point : Shaft.Points)
			{
				Screen.Add(ToScreen(Point));
			}
			const float Reveal = Fade.GetAlpha(Shaft.UpperCell).Alpha;
			Floors.AddConvex(Transform, Screen, FAcDungeonRevealFade::FadeColor(Wash, Reveal));
			Strokes.Reset();
			AcDungeonMap::HatchConvexAcross(Screen, Spacing, FVector2f(1.0f, 1.0f), Strokes);
			AcDungeonMap::HatchConvexAcross(Screen, Spacing, FVector2f(1.0f, -1.0f), Strokes);
			for (const FAcDungeonMapSegment& Stroke : Strokes)
			{
				Lines.AddStroke(Transform, Stroke.A, Stroke.B, 0.8f, FAcDungeonRevealFade::FadeColor(Hatch, Reveal));
			}
			for (int32 Side = 0; Side < Screen.Num(); ++Side)
			{
				Lines.AddStroke(Transform, Screen[Side], Screen[(Side + 1) % Screen.Num()], 1.1f,
					FAcDungeonRevealFade::FadeColor(Ink, Reveal));
			}
		}
	}

	/**
	 * ADR 0058 section 6: the doors the character has seen, in or beside a room it has visited or glimpsed, on the level shown:
	 * each a door slab across the opening it stands in, as a drawn plan shows one (a paper rectangle in an ink outline,
	 * so it never reads as more wall).
	 */
	template <typename ToScreenType>
	static void PaintDoors(const FAcDungeonMapArea& Area, const FAcDungeonMapView& View, const FAcDungeonRevealFade& Fade, int32 Shown,
		const ToScreenType& ToScreen, const FBox2f& Visible, const FSlateRenderTransform& Transform, float Scale, const FColor& Ink,
		const FColor& Paper, FAcDungeonMapInk& Lines)
	{
		if (!View.Doors)
		{
			return;
		}
		const float HalfThickness = FMath::Clamp(Scale * 0.22f, 2.5f, 5.0f);
		for (const FAcDungeonDoor& Door : *View.Doors)
		{
			const FVector2f At(static_cast<float>(Door.Position.X), static_cast<float>(Door.Position.Y));
			const bool bKnownRoom = AcDungeonMap::IsDoorInKnownRoom(Area, Door.Cell, View.Visited, View.Glimpsed, View.bRevealAll);
			if (!bKnownRoom || AcDungeonMap::FindLevel(Area, static_cast<float>(Door.Position.Z)) != Shown || !Visible.IsInside(At))
			{
				continue;
			}
			const FAcDungeonMapSegment Span = AcDungeonMap::FindDoorSpan(Area, Door.Position, Door.AngleDegrees);
			const FVector2f A0 = ToScreen(Span.A);
			const FVector2f B0 = ToScreen(Span.B);
			const FVector2f Inset = (B0 - A0) * 0.1f;
			const FVector2f A = A0 + Inset;
			const FVector2f B = B0 - Inset;
			const FVector2f Across = FVector2f(-(B - A).Y, (B - A).X).GetSafeNormal() * HalfThickness;
			const FVector2f Corners[] = { A + Across, B + Across, B - Across, A - Across };
			const float Reveal = Fade.GetAlpha(Door.Cell).Alpha; // a door comes in with its room
			Lines.AddConvex(Transform, Corners, FAcDungeonRevealFade::FadeColor(Paper, Reveal));
			for (int32 Side = 0; Side < 4; ++Side)
			{
				Lines.AddStroke(Transform, Corners[Side], Corners[(Side + 1) % 4], 1.2f, FAcDungeonRevealFade::FadeColor(Ink, Reveal));
			}
		}
	}

	/**
	 * ADR 0058 section 6's landmarks: the portals, lifestones and switches the character has seen, where a door would be
	 * drawn (in or beside a known room, on the level shown), each an inked symbol on a paper ground so it reads over
	 * walls and floor: a portal a double ring with a swirl in it, a lifestone a cut gem, a switch a lever on its pivot.
	 */
	template <typename ToScreenType>
	static void PaintLandmarks(const FAcDungeonMapArea& Area, const FAcDungeonMapView& View, const FAcDungeonRevealFade& Fade,
		int32 Shown, const ToScreenType& ToScreen, const FBox2f& Visible, const FSlateRenderTransform& Transform, float Scale,
		const FColor& Ink, const FColor& Paper, FAcDungeonMapInk& Lines)
	{
		if (!View.Landmarks)
		{
			return;
		}
		// The colours a portal and a lifestone glow in (the world tooltip's portal badges are the same violet).
		// Each keeps the theme's own alpha, faded with the page as the ink is.
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		const auto Themed = [bHighContrast, &Ink](const TCHAR* Token)
		{
			FLinearColor Color = AcUiTheme::Get().Get(Token, bHighContrast);
			Color.A *= Ink.A / 255.0f;
			return Color.ToFColor(true);
		};
		const FColor PortalViolet = Themed(TEXT("color.portal"));
		const FColor LifestoneBlue = Themed(TEXT("color.lifestone"));
		const float Radius = UAcDungeonMapSurface::GetLandmarkRadius(Scale);
		for (const FAcDungeonLandmark& Landmark : *View.Landmarks)
		{
			const FVector2f At(static_cast<float>(Landmark.Position.X), static_cast<float>(Landmark.Position.Y));
			if (!AcDungeonMap::IsDoorInKnownRoom(Area, Landmark.Cell, View.Visited, View.Glimpsed, View.bRevealAll) ||
				AcDungeonMap::FindLevel(Area, static_cast<float>(Landmark.Position.Z)) != Shown || !Visible.IsInside(At))
			{
				continue;
			}
			const FVector2f Center = ToScreen(At);
			const float Reveal = Fade.GetAlpha(Landmark.Cell).Alpha; // it comes in with its room
			const FColor LandmarkInk = FAcDungeonRevealFade::FadeColor(Ink, Reveal);
			const FColor LandmarkPaper = FAcDungeonRevealFade::FadeColor(Paper, Reveal);
			switch (Landmark.Kind)
			{
			case EAcDungeonLandmarkKind::Portal:
				PaintPortal(Center, Radius, Transform, LandmarkInk, LandmarkPaper, FAcDungeonRevealFade::FadeColor(PortalViolet, Reveal),
					Lines);
				break;
			case EAcDungeonLandmarkKind::Lifestone:
				PaintLifestone(Center, Radius, Transform, LandmarkInk, LandmarkPaper,
					FAcDungeonRevealFade::FadeColor(LifestoneBlue, Reveal), Lines);
				break;
			default:
				PaintSwitch(Center, Radius, Transform, LandmarkInk, LandmarkPaper, Lines);
				break;
			}
		}
	}

	/** Points round a circle (or an ellipse when Squash < 1), counterclockwise from east. */
	static void CirclePoints(const FVector2f& Center, float Radius, int32 Count, TArray<FVector2f>& OutPoints, float Squash = 1.0f)
	{
		OutPoints.Reset();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float Angle = 2.0f * UE_PI * static_cast<float>(Index) / static_cast<float>(Count);
			OutPoints.Add(Center + FVector2f(FMath::Cos(Angle) * Squash, FMath::Sin(Angle)) * Radius);
		}
	}

	static void AddOutline(TConstArrayView<FVector2f> Points, float Width, const FSlateRenderTransform& Transform, const FColor& Color,
		FAcDungeonMapInk& Lines)
	{
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			Lines.AddStroke(Transform, Points[Index], Points[(Index + 1) % Points.Num()], Width, Color);
		}
	}

	/** A stroke along a path whose width runs from WidthStart to WidthEnd, as quads (a spire, a tapering swirl). */
	static void AddTaperedPath(TConstArrayView<FVector2f> Path, float WidthStart, float WidthEnd, const FSlateRenderTransform& Transform,
		const FColor& Color, FAcDungeonMapInk& Lines)
	{
		for (int32 Index = 0; Index + 1 < Path.Num(); ++Index)
		{
			const FVector2f Along = (Path[Index + 1] - Path[Index]).GetSafeNormal();
			const FVector2f Across(-Along.Y, Along.X);
			const float Share = static_cast<float>(Index) / static_cast<float>(Path.Num() - 1);
			const float NextShare = static_cast<float>(Index + 1) / static_cast<float>(Path.Num() - 1);
			const float Half = 0.5f * FMath::Lerp(WidthStart, WidthEnd, Share);
			const float NextHalf = 0.5f * FMath::Lerp(WidthStart, WidthEnd, NextShare);
			// Each quad reaches a little past its end so the joints close.
			const FVector2f A = Path[Index] - Along * 0.3f;
			const FVector2f B = Path[Index + 1] + Along * 0.3f;
			const FVector2f Quad[] = { A + Across * Half, B + Across * NextHalf, B - Across * NextHalf, A - Across * Half };
			Lines.AddConvex(Transform, Quad, Color);
		}
	}

	/** The world tooltip's portal: an upright violet oval in an ink outline, a swirl cut through it in paper. */
	static void PaintPortal(const FVector2f& Center, float Radius, const FSlateRenderTransform& Transform, const FColor& Ink,
		const FColor& Paper, const FColor& Violet, FAcDungeonMapInk& Lines)
	{
		TArray<FVector2f> Oval;
		CirclePoints(Center, Radius, 32, Oval, 0.8f);
		Lines.AddConvex(Transform, Oval, Violet);
		AddOutline(Oval, 1.3f, Transform, Ink, Lines);
		// The swirl: from the middle out one and a half turns, widening, its tail sweeping off to the lower left.
		TArray<FVector2f> Swirl;
		for (int32 Step = 0; Step <= 40; ++Step)
		{
			const float Share = static_cast<float>(Step) / 40.0f;
			const float Angle = UE_PI * 0.5f + Share * 3.5f * UE_PI;
			const float Reach = Radius * (0.06f + 0.6f * Share);
			Swirl.Add(Center + FVector2f(FMath::Cos(Angle) * 0.8f, -FMath::Sin(Angle)) * Reach);
		}
		AddTaperedPath(Swirl, Radius * 0.12f, Radius * 0.26f, Transform, Paper, Lines);
	}

	/**
	 * The game's lifestone, its crystal alone (the user's call: "just the blue gem in the middle is plenty"): a blue crystal
	 * point down, a jagged crown, widest a third of the way down, its facets ruled and a spot of light in it.
	 */
	static void PaintLifestone(const FVector2f& Center, float Radius, const FSlateRenderTransform& Transform, const FColor& Ink,
		const FColor& Paper, const FColor& Blue, FAcDungeonMapInk& Lines)
	{
		const auto At = [&Center, Radius](float X, float Y) { return Center + FVector2f(X, Y) * Radius; };
		const FVector2f Crystal[] = { At(-0.16f, -0.92f), At(0.14f, -0.86f), At(0.44f, -0.2f), At(0.0f, 0.92f), At(-0.44f, -0.2f) };
		Lines.AddConvex(Transform, Crystal, Blue);
		AddOutline(Crystal, 1.2f, Transform, Ink, Lines);
		Lines.AddStroke(Transform, At(-0.16f, -0.92f), At(-0.07f, -0.2f), 0.7f, Ink);
		Lines.AddStroke(Transform, At(-0.44f, -0.2f), At(0.44f, -0.2f), 0.7f, Ink);
		Lines.AddStroke(Transform, At(-0.07f, -0.2f), At(0.0f, 0.92f), 0.7f, Ink);
		TArray<FVector2f> Glow;
		CirclePoints(At(0.08f, -0.38f), Radius * 0.11f, 10, Glow);
		Lines.AddConvex(Transform, Glow, Paper);
	}

	static void PaintSwitch(const FVector2f& Center, float Radius, const FSlateRenderTransform& Transform, const FColor& Ink,
		const FColor& Paper, FAcDungeonMapInk& Lines)
	{
		// A lever thrown on its pivot: a half-round base, the handle up and to the right, a knob on its end.
		TArray<FVector2f> Base;
		const FVector2f Pivot = Center + FVector2f(0.0f, Radius * 0.45f);
		for (int32 Index = 0; Index <= 10; ++Index)
		{
			const float Angle = UE_PI + UE_PI * static_cast<float>(Index) / 10.0f;
			Base.Add(Pivot + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * (Radius * 0.6f));
		}
		Lines.AddConvex(Transform, Base, Paper);
		AddOutline(Base, 1.3f, Transform, Ink, Lines);
		const FVector2f Knob = Center + FVector2f(Radius * 0.7f, -Radius * 0.8f);
		Lines.AddStroke(Transform, Pivot, Knob, 1.6f, Ink);
		TArray<FVector2f> KnobPoints;
		CirclePoints(Knob, Radius * 0.28f, 12, KnobPoints);
		Lines.AddConvex(Transform, KnobPoints, Ink);
	}

	/** One authored layer (white on alpha) drawn into a box, tinted; UV is the part of the texture drawn there. */
	static void PaintArt(FSlateBrush& Brush, UTexture2D* Texture, const FGeometry& Geometry, const FVector2f& At,
		const FVector2f& Extent, const FLinearColor& Tint, FSlateWindowElementList& OutDrawElements, int32 Layer,
		const FBox2f& UV = FBox2f(FVector2f(0.0f), FVector2f(1.0f)))
	{
		if (!Texture)
		{
			return;
		}
		Brush.SetResourceObject(Texture);
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.ImageSize = FVector2D(Extent);
		Brush.SetUVRegion(UV);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, Geometry.ToPaintGeometry(Extent, FSlateLayoutTransform(At)),
			&Brush, ESlateDrawEffect::None, Tint);
	}

	/**
	 * A banner layer in three pieces: its curled ends at their own width (EndWidth) and its straight band stretched
	 * between them. (A box brush did the same in one draw, but smeared the stretched band's edges.)
	 */
	static void PaintBanner(FSlateBrush (&Brushes)[3], UTexture2D* Texture, const FGeometry& Geometry, const FVector2f& At,
		const FVector2f& Extent, float EndWidth, const FLinearColor& Tint, FSlateWindowElementList& OutDrawElements, int32 Layer)
	{
		const float Middle = FMath::Max(Extent.X - 2.0f * EndWidth, 0.0f);
		PaintArt(Brushes[0], Texture, Geometry, At, FVector2f(EndWidth, Extent.Y), Tint, OutDrawElements, Layer,
			FBox2f(FVector2f(0.0f, 0.0f), FVector2f(GBannerEndShare, 1.0f)));
		PaintArt(Brushes[1], Texture, Geometry, At + FVector2f(EndWidth, 0.0f), FVector2f(Middle, Extent.Y), Tint, OutDrawElements,
			Layer, FBox2f(FVector2f(GBannerEndShare, 0.0f), FVector2f(1.0f - GBannerEndShare, 1.0f)));
		PaintArt(Brushes[2], Texture, Geometry, At + FVector2f(EndWidth + Middle, 0.0f), FVector2f(EndWidth, Extent.Y), Tint,
			OutDrawElements, Layer, FBox2f(FVector2f(1.0f - GBannerEndShare, 0.0f), FVector2f(1.0f, 1.0f)));
	}

	/** The compass rose and the title banner; each left out when the page is too small for it (see the minimums). */
	void PaintOrnaments(const UAcDungeonMapSurface& Surface, const FGeometry& Geometry, const FVector2f& Size, float Opacity,
		int32 Shown, int32 LevelCount, FSlateWindowElementList& OutDrawElements, int32 Layer) const
	{
		using AcTextStyle::EAcPaletteRole;
		// The ornaments' paper: the ground a touch toward the rule, so a fill reads as the textured page, not a white patch.
		FLinearColor Fill = FMath::Lerp(AcTextStyle::Color(EAcPaletteRole::DocumentGround, 1.0f),
			AcTextStyle::Color(EAcPaletteRole::DocumentRule, 1.0f), 0.10f);
		Fill.A = 0.9f * Opacity;
		const FLinearColor Ink = AcTextStyle::Color(EAcPaletteRole::DocumentInk, 0.92f * Opacity);
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		if (Size.X >= GRoseMinimumPage && Size.Y >= GRoseMinimumPage * 0.75f)
		{
			const float RoseWidth = FMath::Clamp(FMath::Min(Size.X, Size.Y) * 0.16f, 64.0f, 112.0f);
			const FVector2f RoseExtent(RoseWidth, RoseWidth * GRoseAspect);
			const FVector2f RoseAt = Size - FVector2f(GOrnamentMargin) - RoseExtent;
			PaintArt(RoseFillBrush, Surface.GetPageArt(EAcDungeonPageArt::RoseFill), Geometry, RoseAt, RoseExtent, Fill,
				OutDrawElements, Layer);
			PaintArt(RoseInkBrush, Surface.GetPageArt(EAcDungeonPageArt::RoseInk), Geometry, RoseAt, RoseExtent, Ink,
				OutDrawElements, Layer + 1);
			// North, above the north point (the art carries no lettering).
			const FSlateFontInfo NorthFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Tab, AcTextStyle::EAcTextSurface::Hud, 14);
			const FString North = NSLOCTEXT("MattekarMap", "DungeonPageNorth", "N").ToString();
			const FVector2f NorthSize = UE::Slate::CastToVector2f(Measure->Measure(North, NorthFont));
			FSlateDrawElement::MakeText(OutDrawElements, Layer + 2, Geometry.ToPaintGeometry(FSlateLayoutTransform(
				FVector2f(RoseAt.X + (RoseExtent.X - NorthSize.X) * 0.5f, RoseAt.Y - NorthSize.Y + 2.0f))),
				North, NorthFont, ESlateDrawEffect::None, Ink);
		}
		if (Size.X < GBannerMinimumPage || Size.Y < GBannerMinimumPage * 0.75f || Surface.GetTitle().IsEmpty())
		{
			return;
		}
		// The banner fits the name. Its band only ever stretches (squeezed, the band's gently curved edges smear), so on a
		// narrow page the whole banner, its type with it, scales down; a name too long for the room steps the face down.
		const FString Name = Surface.GetTitle().ToString();
		const float MaximumWidth = Size.X * 0.55f;
		const float BannerHeight = FMath::Min(GBannerHeight, MaximumWidth / GBannerAspect);
		const float Scale = BannerHeight / GBannerHeight;
		const FVector2f BannerImage(BannerHeight * GBannerAspect, BannerHeight);
		const float BandInset = BannerImage.X * GBannerBandInset;
		const float Padding = GBannerTextPadding * Scale;
		int32 NameSizePoints = FMath::Max(FMath::RoundToInt32(16.0f * Scale), 11);
		FSlateFontInfo NameFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Tab, AcTextStyle::EAcTextSurface::Hud, NameSizePoints);
		FVector2f NameSize = UE::Slate::CastToVector2f(Measure->Measure(Name, NameFont));
		while (NameSize.X + 2.0f * (BandInset + Padding) > MaximumWidth && NameSizePoints > 11)
		{
			NameFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Tab, AcTextStyle::EAcTextSurface::Hud, --NameSizePoints);
			NameSize = UE::Slate::CastToVector2f(Measure->Measure(Name, NameFont));
		}
		const float BannerWidth = FMath::Min(FMath::Max(NameSize.X + 2.0f * (BandInset + Padding), BannerImage.X), MaximumWidth);
		const FSlateFontInfo LevelFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud,
			FMath::Max(FMath::RoundToInt32(12.0f * Scale), 10));
		const FString Level = FText::Format(NSLOCTEXT("MattekarMap", "DungeonPageLevel", "Level {0} of {1}"),
			FText::AsNumber(Shown + 1), FText::AsNumber(LevelCount)).ToString();
		const FVector2f LevelSize = UE::Slate::CastToVector2f(Measure->Measure(Level, LevelFont));
		const float LevelTop = BannerHeight * (GBannerBandBottom + 0.05f);
		const FVector2f BannerAt(GOrnamentMargin, Size.Y - GOrnamentMargin - LevelTop - LevelSize.Y);
		const FVector2f BannerExtent(BannerWidth, BannerHeight);
		PaintBanner(BannerFillBrushes, Surface.GetPageArt(EAcDungeonPageArt::BannerFill), Geometry, BannerAt, BannerExtent,
			BannerImage.X * GBannerEndShare, Fill, OutDrawElements, Layer);
		PaintBanner(BannerInkBrushes, Surface.GetPageArt(EAcDungeonPageArt::BannerInk), Geometry, BannerAt, BannerExtent,
			BannerImage.X * GBannerEndShare, Ink, OutDrawElements, Layer + 1);
		const float BandMiddle = BannerAt.Y + BannerHeight * (GBannerBandTop + GBannerBandBottom) * 0.5f;
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 2, Geometry.ToPaintGeometry(FSlateLayoutTransform(
			FVector2f(BannerAt.X + (BannerWidth - NameSize.X) * 0.5f, BandMiddle - NameSize.Y * 0.5f))),
			Name, NameFont, ESlateDrawEffect::None, AcTextStyle::Color(EAcPaletteRole::DocumentInk, Opacity));
		// The level under the band, between two short rules.
		const FVector2f LevelAt(BannerAt.X + (BannerWidth - LevelSize.X) * 0.5f, BannerAt.Y + LevelTop);
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 2, Geometry.ToPaintGeometry(FSlateLayoutTransform(LevelAt)),
			Level, LevelFont, ESlateDrawEffect::None, AcTextStyle::Color(EAcPaletteRole::DocumentInkMuted, Opacity));
		const float RuleY = LevelAt.Y + LevelSize.Y * 0.55f;
		for (const float Side : { -1.0f, 1.0f })
		{
			const float Inner = Side < 0.0f ? LevelAt.X - 6.0f : LevelAt.X + LevelSize.X + 6.0f;
			FSlateDrawElement::MakeLines(OutDrawElements, Layer + 2, Geometry.ToPaintGeometry(),
				TArray<FVector2f>{ FVector2f(Inner, RuleY), FVector2f(Inner + Side * 18.0f, RuleY) }, ESlateDrawEffect::None,
				AcTextStyle::Color(EAcPaletteRole::DocumentInkMuted, 0.7f * Opacity), true, 1.0f);
		}
	}

	/** The player's arrow, north-up so it turns with the heading; faded when another level is shown. */
	template <typename ToScreenType>
	static void PaintPlayer(const FAcDungeonMapView& View, const ToScreenType& ToScreen, int32 Shown, float Opacity,
		const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 Layer, const FSlateResourceHandle& Handle)
	{
		const FVector2f At = ToScreen(FVector2f(static_cast<float>(View.Position.X), static_cast<float>(View.Position.Y)));
		const float Radians = FMath::DegreesToRadians(View.bHeadingValid ? View.HeadingDegrees : 0.0f);
		const FVector2f Ahead(FMath::Sin(Radians), -FMath::Cos(Radians));
		const FVector2f Across(-Ahead.Y, Ahead.X);
		const FVector2f Tip = At + Ahead * 9.0f;
		const FVector2f Right = At - Ahead * 6.0f + Across * 6.5f;
		const FVector2f Notch = At - Ahead * 2.5f;
		const FVector2f Left = At - Ahead * 6.0f - Across * 6.5f;
		// A red ink arrow on the page (the document's link red), outlined in ink.
		const float Alpha = Opacity * (View.PlayerLevel == Shown ? 1.0f : 0.4f);
		const FColor Packed = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentLink, Alpha).ToFColor(true);
		const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
		TArray<FSlateVertex> Vertices;
		for (const FVector2f& Point : { Tip, Right, Notch, Left })
		{
			Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Point, FVector2f::ZeroVector, Packed));
		}
		TArray<SlateIndex> Indices = { 0, 1, 2, 0, 2, 3 };
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, Layer, Handle, Vertices, Indices, nullptr, 0, 0);
		FSlateDrawElement::MakeLines(OutDrawElements, Layer + 1, Geometry.ToPaintGeometry(),
			TArray<FVector2f>{ Tip, Right, Notch, Left, Tip }, ESlateDrawEffect::None,
			AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentInk, 0.85f * Alpha), true, 1.0f);
	}

	TWeakObjectPtr<UAcDungeonMapSurface> Owner;
	mutable FSlateBrush FibreBrush;
	mutable FSlateBrush EdgeBrush;
	mutable FSlateBrush RoseFillBrush;
	mutable FSlateBrush RoseInkBrush;
	mutable FSlateBrush BannerFillBrushes[3];
	mutable FSlateBrush BannerInkBrushes[3];
	bool bDragging = false;
	bool bRightPressed = false;
	bool bMoved = false;
	FVector2f PressLocal{FVector2f::ZeroVector};
	FString PressedMarkerId;
	/** How far a press may move (layout units) and still be a click. */
	static constexpr float DragThreshold = 3.0f;
	FVector2f LastPointer{FVector2f::ZeroVector};
};

UAcDungeonMapSurface::UAcDungeonMapSurface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UAcDungeonMapSurface::SetDungeonMaps(UAcDungeonMapService* InDungeonMaps)
{
	DungeonMaps = InDungeonMaps;
	RevealFade = FAcDungeonRevealFade();
	RevealFadeArea = MAX_uint64;
	RevealFadeLevel = INDEX_NONE;
}

void UAcDungeonMapSurface::AdvanceRevealFade(const FAcDungeonMapView& View, double NowSeconds)
{
	UAcDungeonMapService* Service = DungeonMaps.Get();
	if (!Service || !View.Area.IsValid())
	{
		return;
	}
	const FAcDungeonMapArea& Area = *View.Area;
	const uint64 AreaKey = UAcDungeonMapService::GetAreaKey(Area);
	const int32 Level = GetShownLevel();
	if (AreaKey != RevealFadeArea || Level != RevealFadeLevel)
	{
		// Another level or dungeon (or the first paint): from where the last page showing it left off.
		RevealFade = FAcDungeonRevealFade();
		RevealFade.Start(Service->GetMapRevealsShown(Area, Level));
		RevealFadeArea = AreaKey;
		RevealFadeLevel = Level;
	}
	RevealFade.Update(View, NowSeconds);
	Service->SetMapRevealsShown(Area, Level, RevealFade.GetShownThrough());
}

bool UAcDungeonMapSurface::GetView(FAcDungeonMapView& OutView) const
{
	const UAcDungeonMapService* Service = DungeonMaps.Get();
	return Service && Service->GetView(OutView) && OutView.Area.IsValid();
}

bool UAcDungeonMapSurface::Synchronize()
{
	FAcDungeonMapView View;
	const TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> Area = GetView(View) ? View.Area : nullptr;
	if (ShownArea.Pin() == Area)
	{
		return false;
	}
	ShownArea = Area;
	if (Area.IsValid())
	{
		// Another dungeon (or the same one rebuilt): follow the player at its level again, at the zoom last used there.
		bFollowPlayer = true;
		ChosenLevel = INDEX_NONE;
		const int32 Remembered = DungeonMaps.IsValid() ? DungeonMaps->FindViewZoom(*Area) : INDEX_NONE;
		if (Remembered != INDEX_NONE)
		{
			ZoomStep = FMath::Clamp(Remembered, 0, GDungeonZoomStepCount - 1);
		}
	}
	ViewChanged.Broadcast();
	return true;
}

float UAcDungeonMapSurface::GetPixelsPerMetre() const
{
	return GDungeonZoomSteps[FMath::Clamp(ZoomStep, 0, GDungeonZoomStepCount - 1)];
}

FVector2f UAcDungeonMapSurface::GetCenter(const FAcDungeonMapView& View) const
{
	return bFollowPlayer ? FVector2f(static_cast<float>(View.Position.X), static_cast<float>(View.Position.Y)) : PannedCenter;
}

void UAcDungeonMapSurface::ZoomBy(int32 Steps)
{
	ZoomAbout(Steps, FVector2f::ZeroVector);
}

void UAcDungeonMapSurface::ZoomAbout(int32 Steps, const FVector2f& Anchor)
{
	const int32 Next = FMath::Clamp(ZoomStep + Steps, 0, GDungeonZoomStepCount - 1);
	if (Next == ZoomStep)
	{
		return;
	}
	FAcDungeonMapView View;
	if (!bFollowPlayer && GetView(View))
	{
		// Keep the point under the pointer where it is.
		const FVector2f Under = PannedCenter + FVector2f(Anchor.X, -Anchor.Y) / GetPixelsPerMetre();
		ZoomStep = Next;
		PannedCenter = Under - FVector2f(Anchor.X, -Anchor.Y) / GetPixelsPerMetre();
	}
	else
	{
		ZoomStep = Next; // following keeps following, as the Dereth view does
	}
	if (const TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> Area = ShownArea.Pin(); Area.IsValid() && DungeonMaps.IsValid())
	{
		DungeonMaps->RememberViewZoom(*Area, ZoomStep);
	}
	ViewChanged.Broadcast();
}

bool UAcDungeonMapSurface::CanZoomIn() const
{
	return ZoomStep < GDungeonZoomStepCount - 1;
}

bool UAcDungeonMapSurface::CanZoomOut() const
{
	return ZoomStep > 0;
}

void UAcDungeonMapSurface::PanBy(const FVector2f& Delta)
{
	FAcDungeonMapView View;
	if (!GetView(View) || Delta.IsNearlyZero())
	{
		return;
	}
	if (bFollowPlayer)
	{
		PannedCenter = GetCenter(View);
		bFollowPlayer = false;
		ViewChanged.Broadcast();
	}
	PannedCenter += FVector2f(-Delta.X, Delta.Y) / GetPixelsPerMetre();
}

void UAcDungeonMapSurface::SetFollowPlayer(bool bFollow)
{
	if (bFollowPlayer != bFollow || (bFollow && ChosenLevel != INDEX_NONE))
	{
		bFollowPlayer = bFollow;
		if (bFollow)
		{
			ChosenLevel = INDEX_NONE; // following the player follows its level too
		}
		ViewChanged.Broadcast();
	}
}

void UAcDungeonMapSurface::ShowLevel(int32 Level)
{
	FAcDungeonMapView View;
	const bool bHaveView = GetView(View);
	const int32 Resolved = bHaveView && Level == View.PlayerLevel ? INDEX_NONE : Level;
	if (ChosenLevel == Resolved)
	{
		return;
	}
	if (Resolved != INDEX_NONE && bFollowPlayer && bHaveView)
	{
		// Another level stops following: the view holds where it is until Follow.
		PannedCenter = GetCenter(View);
		bFollowPlayer = false;
	}
	ChosenLevel = Resolved;
	ViewChanged.Broadcast();
}

int32 UAcDungeonMapSurface::GetShownLevel() const
{
	FAcDungeonMapView View;
	if (!GetView(View))
	{
		return 0;
	}
	return ChosenLevel != INDEX_NONE && View.Area->LevelHeights.IsValidIndex(ChosenLevel) ? ChosenLevel : View.PlayerLevel;
}

UTexture2D* UAcDungeonMapSurface::GetPageArt(EAcDungeonPageArt Art) const
{
	const int32 Index = static_cast<int32>(Art);
	return PageArt.IsValidIndex(Index) ? PageArt[Index].Get() : nullptr;
}

static UTexture2D* LoadPageArt(const TCHAR* Path)
{
	UTexture2D* Texture = Cast<UTexture2D>(FSoftObjectPath(Path).TryLoad());
	if (!Texture)
	{
		static TSet<FString> Reported;
		bool bAlreadyReported = false;
		Reported.Add(Path, &bAlreadyReported);
		if (!bAlreadyReported)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Map: the dungeon page art %s did not load; the page draws without it"), Path);
		}
	}
	return Texture;
}

TSharedRef<SWidget> UAcDungeonMapSurface::RebuildWidget()
{
	if (!IsDesignTime())
	{
		PageArt.SetNum(static_cast<int32>(EAcDungeonPageArt::Count));
		for (int32 Index = 0; Index < PageArt.Num(); ++Index)
		{
			if (!PageArt[Index])
			{
				PageArt[Index] = LoadPageArt(GPageArtPaths[Index]);
			}
		}
	}
	SurfaceSlate = SNew(SAcDungeonMapSurface).Owner(this);
	return SurfaceSlate.ToSharedRef();
}

void UAcDungeonMapSurface::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	SurfaceSlate.Reset();
}

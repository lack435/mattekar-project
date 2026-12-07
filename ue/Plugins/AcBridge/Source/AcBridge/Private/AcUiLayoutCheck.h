#pragma once

#include "AcHudPanel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Layout/Margin.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "Widgets/Layout/Anchors.h"

class FJsonObject;
class UWorld;

/**
 * ADR 0046 P1 tooling: the layout checker behind ac_ui layout_check. It places every
 * constructed panel's frame at a set of resolutions and UI scales by the same canvas-slot
 * arithmetic Slate uses (SConstraintCanvas, UAcHudPanel::ApplyViewportRelativeLayout), then
 * reports overlaps, bodies and drag handles off-screen, and, in the live case, any panel whose
 * modelled rect disagrees with the rect Slate actually arranged or that takes clicks outside
 * its frame. Everything but RunLive is pure.
 */
namespace AcUiLayoutCheck
{
	/** Which placement to check: the authored defaults, or the layout the player left. */
	enum class ESource : uint8
	{
		Default,
		Current,
	};

	enum class ESeverity : uint8
	{
		Info,
		Warning,
		Error,
	};

	enum class EFindingKind : uint8
	{
		Overlap,
		Offscreen,
		/** The drag handle lies wholly off-screen, so the window cannot be dragged back. */
		DragHandleOffscreen,
		/** Live case only: the model and Slate disagree about where the panel is. */
		ModelMismatch,
		/**
		 * Live case only: a shown panel takes clicks outside its frame (HudLayoutRoot), so
		 * it swallows presses meant for the panels and world under it. It covers the chain
		 * from the panel inward to its frame only, not the frame's siblings or a nested
		 * UserWidget between them.
		 */
		RootHitTestable,
		/**
		 * Live case only: two shown windows (window or contextual tier) share a viewport
		 * z-order, so which paints on top is an accident of the order they were added in.
		 */
		SharedWindowZ,
		/**
		 * Live case only (ADR 0046 P3): a shown panel's text is wider than the box Slate gave it
		 * (a label, a tab, a button caption), so it is cut off or runs under its neighbour.
		 * Text that wraps to its box is not reported. One finding per text.
		 */
		ContentOverflow,
	};

	/** Live-measured: one text of a shown panel that its box cuts off. */
	struct FContentOverflow
	{
		FString Text;
		/** The text block's box, in the viewport's layout units. */
		FBox2D Rect = FBox2D(ForceInit);
		/** Layout units of text beyond the box. */
		double Shortfall = 0.0;
	};

	struct FPanelInput
	{
		FName Id = NAME_None;
		bool bRegistered = false;
		EAcUiTier Tier = EAcUiTier::Hud;
		int32 ZOrder = INDEX_NONE;
		/** Why the panel is not placed (not_constructed, requires_detach, shell, ...); empty when it is. */
		FString UnmeasuredReason;
		FAcHudPanelLayoutFacts Facts;
		/** Measured by RunLive for a shown panel; the live case reports each. */
		TArray<FContentOverflow> ContentOverflows;
		/**
		 * ADR 0046 P3: the panel's part in docking (UAcUiWindowManager::DescribeDock). A dock host's
		 * group is laid out again for each case of the current layout, so its docked guests sit
		 * against it there as they would in play, and the seam between them is no overlap.
		 */
		FAcUiDockReport Dock;
	};

	struct FCase
	{
		FString Label;
		FIntPoint Pixels = FIntPoint::ZeroValue;
		float UiScale = 1.0f;
		/** The full-viewport canvas size in layout units. */
		FVector2D LayoutSize = FVector2D::ZeroVector;
		/** The editor's current viewport, where the model is checked against Slate. */
		bool bLive = false;
	};

	/** Layout units beyond each viewport edge. */
	struct FOverflow
	{
		double Left = 0.0;
		double Top = 0.0;
		double Right = 0.0;
		double Bottom = 0.0;
	};

	/** One finding, or a group of the same (kind, a, b) across cases with its worst case. */
	struct FFinding
	{
		EFindingKind Kind = EFindingKind::Overlap;
		ESeverity Severity = ESeverity::Info;
		FName A = NAME_None;
		/** The other panel of an overlap; none otherwise. */
		FName B = NAME_None;
		int32 CaseCount = 1;
		/** Index into FReport::Cases of the worst case. */
		int32 WorstCase = INDEX_NONE;
		/**
		 * Overlap: the intersection; offscreen: the panel; handle: the handle; mismatch: live;
		 * root hit-testable: the canvas the root spans.
		 */
		FBox2D Rect = FBox2D(ForceInit);
		double Area = 0.0;
		/** Overlap: the intersection's share of the smaller panel's area. */
		double Fraction = 0.0;
		FOverflow Overflow;
		/** Mismatch: the modelled rect, and the largest edge difference from the live one. */
		FBox2D Expected = FBox2D(ForceInit);
		double Delta = 0.0;
		/** Root hit-testable: the widget that takes the clicks (FAcHudPanelLayoutFacts::RootHitTestWidget). */
		FName Widget = NAME_None;
		/** Shared window z: the z-order both windows have. */
		int32 ZOrder = INDEX_NONE;
		/** Content overflow: the text that does not fit, and the layout units of it cut off. */
		FString Text;
		double Shortfall = 0.0;
	};

	struct FOptions
	{
		ESource Source = ESource::Default;
		/** Report only findings involving one of these ids; empty for all. */
		TArray<FName> Panels;
	};

	/** The whole check, inputs included, so ToJson needs nothing else. */
	struct FReport
	{
		FOptions Options;
		TArray<FPanelInput> Inputs;
		TArray<FCase> Cases;
		/** Ungrouped findings per case, after the panel filter. */
		TArray<int32> CaseFindingCounts;
		TArray<FFinding> Findings;
		int32 ErrorCount = 0;
		int32 WarningCount = 0;
		int32 InfoCount = 0;
	};

	/** A canvas slot's arranged rect, exactly as SConstraintCanvas::ArrangeLayeredChildren does it. */
	FBox2D ArrangeCanvasSlot(const FAnchors& Anchors, const FMargin& Offsets, const FVector2D& Alignment,
		bool bAutoSize, const FVector2D& DesiredSize, const FVector2D& ParentSize);
	/** A saved-anchor panel's rect: its centre clamped inside the parent, or centred when too big. */
	FBox2D ArrangeSavedAnchor(const FVector2D& Anchor, const FVector2D& Size, const FVector2D& ParentSize);
	/** The layout units a viewport of Pixels spans at a DPI-curve scale and a UI scale. */
	FVector2D LayoutSizeFor(const FIntPoint& Pixels, float CurveScale, float UiScale);

	/** Why facts cannot be placed from Source, or null when they can. */
	const TCHAR* FindUnmeasuredReason(const FAcHudPanelLayoutFacts& Facts, ESource Source);
	/**
	 * The panel's frame on a canvas of ParentSize. Default: the authored slot at the default
	 * size. Current: the saved-anchor clamp at the current size, else the authored slot at it.
	 * False for an unmeasured panel.
	 */
	bool Place(const FPanelInput& Input, const FVector2D& ParentSize, ESource Source, FBox2D& OutRect);
	/**
	 * The model of the panel's actual live state (Current at its live canvas size), whatever
	 * source the report checks, for the parity check. False unless it is shown with a live rect.
	 */
	bool PlaceLive(const FPanelInput& Input, FBox2D& OutRect);
	/** The drag handle over a frame rect; false with no handle or an unmodelled one. */
	bool PlaceDragHandle(const FAcHudDragHandleFacts& Handle, const FBox2D& Frame, FBox2D& OutRect);
	/** The severity of two panels overlapping, from their tiers. */
	ESeverity OverlapSeverity(const FPanelInput& A, const FPanelInput& B);

	FReport Check(TArray<FPanelInput> Inputs, TArray<FCase> Cases, const FOptions& Options);
	TSharedRef<FJsonObject> ToJson(const FReport& Report);

	const TCHAR* SourceJsonName(ESource Source);
	const TCHAR* FindingKindJsonName(EFindingKind Kind);
	const TCHAR* SeverityJsonName(ESeverity Severity);

	/** What an agent asked for; empty lists take the defaults. */
	struct FLiveRequest
	{
		ESource Source = ESource::Default;
		TArray<FIntPoint> Resolutions;
		TArray<float> UiScales;
		TArray<FName> Panels;
	};

	/** The resolutions and UI scales checked when a request names none. */
	TArray<FIntPoint> GetDefaultResolutions();
	TArray<float> GetDefaultUiScales();

	/** Measure this world's panels and check them. False without a game viewport. */
	bool RunLive(UWorld& World, const FLiveRequest& Request, FReport& OutReport, FString& OutError);
}

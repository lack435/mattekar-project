#include "AcHudPanel.h"

#include "AcHudVisibility.h"
#include "AcShellGamepad.h"
#include "SAcHudPanelCache.h"
#include "Kit/AcUiTextWrap.h"
#include "Kit/AcUiWindowFrame.h"

#include "Components/InvalidationBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

// #2475 (review 27): a window lays out on its first paint. Slate ticks a widget inside its paint, after the window's
// prepass and before the widget arranges its children, so a pass in the tick of the panel's outermost box, from this
// paint's geometry, is the layout the same paint shows (AcUiTextWrap::SettleLayout). The box paints after the panel's
// own NativeTick, so what a subclass changes there is settled too.

static TAutoConsoleVariable<int32> CVarUiLayoutSettle(
	TEXT("ac.UiLayoutSettle"), 1,
	TEXT("Diagnostic: 1 (default) settles a HUD panel's layout on the paint that shows a change (#2475); 0 turns the ")
	TEXT("pass off, so wrapping text and scroll bars settle a frame or two late as the engine leaves them."),
	ECVF_Default);

bool UAcHudPanel::IsLayoutSettleEnabled()
{
	return CVarUiLayoutSettle.GetValueOnGameThread() != 0;
}

TSharedRef<SWidget> UAcHudPanel::MakeLayoutSettleBox(const TSharedRef<SWidget>& Content)
{
	TWeakObjectPtr<UAcHudPanel> WeakPanel(this);
	return AcUiTextWrap::MakeLayoutSettleBox(Content, [WeakPanel](SWidget& Child, const FGeometry& Geometry)
		{
			if (UAcHudPanel* Panel = WeakPanel.Get())
			{
				Panel->TickLayoutSettle(Child, Geometry);
			}
		});
}

float UAcHudPanel::KeepScrollBarRoom(UScrollBox& ScrollBox)
{
	LayoutSettleScrollBoxes.AddUnique(&ScrollBox);
	RequestLayoutSettle();
	return ScrollBox.GetCachedWidget().IsValid() ? AcUiTextWrap::ReserveScrollBarRoom(ScrollBox) : 0.0f;
}

void UAcHudPanel::SettleThroughCache(UInvalidationBox& Cache)
{
	LayoutSettleCaches.AddUnique(&Cache);
	RequestLayoutSettle();
}

static TAutoConsoleVariable<int32> CVarUiPanelCache(
	TEXT("ac.UiPanelCache"), 1,
	TEXT("Diagnostic: 1 (default) paints an idle HUD element from Slate's cache (#10450); 0 lays it out and paints it ")
	TEXT("in full every frame."),
	ECVF_Default);

/** How long after its last use a HUD element still paints in full: longer than any fade the kit paints by the clock. */
static constexpr double GAcUiPanelCacheRestSeconds = 0.5;

bool UAcHudPanel::MayPaintFromCache()
{
	if (!PaintsFromCache() || CVarUiPanelCache.GetValueOnGameThread() == 0)
	{
		return false;
	}
	// What the kit paints from the pointer, a drag, the focus and the pad it reads as it paints, and does not always
	// repaint for; an element in use is worth painting in full.
	const TSharedPtr<SWidget> Gate = ShowHudBox.Pin();
	if (!Gate || !Gate->GetVisibility().IsVisible())
	{
		return false; // Not painted: a cache would take changes in and never show them.
	}
	const double Now = FPlatformTime::Seconds();
	if (Gate->IsHovered() || Gate->HasFocusedDescendants() || FSlateApplication::Get().IsDragDropping() ||
		AcShellGamepad::IsLeading() || IsHudLayoutUnlocked() || AcHudVisibility::IsOriginalViewPresented(GetWorld()))
	{
		LastUsedSeconds = Now;
		return false;
	}
	return Now - LastUsedSeconds > GAcUiPanelCacheRestSeconds;
}

void UAcHudPanel::SetLayoutSettleCachesEnabled(bool bEnabled)
{
	if (const TSharedPtr<SAcHudPanelCache> Content = ContentCache.Pin())
	{
		Content->SetCaching(bEnabled && MayPaintFromCache());
		Content->TakeChanges();
	}
	for (int32 Index = LayoutSettleCaches.Num() - 1; Index >= 0; --Index)
	{
		UInvalidationBox* Cache = LayoutSettleCaches[Index].Get();
		if (!Cache)
		{
			LayoutSettleCaches.RemoveAtSwap(Index);
		}
		else if (Cache->GetCanCache() != bEnabled)
		{
			// Turning it back on rebuilds the cache from that paint (Slate takes the slow path once).
			Cache->SetCanCache(bEnabled);
			if (const TSharedPtr<SWidget> Slate = Cache->GetCachedWidget())
			{
				// This paint's prepass is over: the next one lays out what changed since, which a cache that saw no change
				// would skip.
				Slate->MarkPrepassAsDirty();
			}
		}
	}
}

void UAcHudPanel::HandleLayoutSettleVisibilityChanged(ESlateVisibility InVisibility)
{
	if (InVisibility != ESlateVisibility::Collapsed && InVisibility != ESlateVisibility::Hidden)
	{
		RequestLayoutSettle();
	}
	else
	{
		// #2655: a hidden panel does not tick, so it lets go of its move or resize cursor now.
		ReleaseLayoutCursorLease();
	}
}

void UAcHudPanel::TickLayoutSettle(SWidget& Content, const FGeometry& Geometry)
{
	// A seed that has painted goes back to plain AutoWrapText, at the size it painted, so a later change of column
	// behaves as it always did. One still out of view keeps its seed (a few checks a frame, only while any is held).
	AcUiTextWrap::ReleaseSettleSeeds(LayoutSettleSeeds);
	if (!IsLayoutSettleEnabled())
	{
		AcUiTextWrap::ReleaseSettleSeeds(LayoutSettleSeeds, true);
		SetLayoutSettleCachesEnabled(true);
		return;
	}
	const FVector2D Canvas(Geometry.GetLocalSize());
	// A resizable window's size is its size box's (a resize changes it); any other frame changes size only with what
	// it shows, which its owner asks to settle.
	const FVector2D Frame = HudResizableRoot != nullptr
		? FVector2D(HudResizableRoot->GetWidthOverride(), HudResizableRoot->GetHeightOverride()) : FVector2D::ZeroVector;
	if (!bLayoutSettlePending && Canvas.Equals(LayoutSettleCanvas, 0.5) && Frame.Equals(LayoutSettleFrame, 0.5) &&
		!HasSettleWatchMoved())
	{
		SetLayoutSettleCachesEnabled(true);
		return;
	}
	const double Start = FPlatformTime::Seconds();
	bLayoutSettlePending = false;
	// #2427: this paint lays a cached body out and paints it in full, as an uncached one, so what the pass changes in
	// it shows now; the next paint with no pass caches it again.
	SetLayoutSettleCachesEnabled(false);
	for (int32 Index = LayoutSettleScrollBoxes.Num() - 1; Index >= 0; --Index)
	{
		if (UScrollBox* ScrollBox = LayoutSettleScrollBoxes[Index].Get())
		{
			AcUiTextWrap::ReserveScrollBarRoom(*ScrollBox);
		}
		else
		{
			LayoutSettleScrollBoxes.RemoveAtSwap(Index);
		}
	}
	// S2: the frame's footer keeps its actions (a prompt's question) within the width this paint gives the frame.
	FGeometry FrameGeometry;
	const TSharedPtr<SWidget> FrameWidget = WindowFrame ? WindowFrame->GetCachedWidget() : nullptr;
	const bool bFrameWidthChanged = FrameWidget.IsValid() &&
		AcUiTextWrap::FindArrangedGeometry(Content, Geometry, *FrameWidget, FrameGeometry) &&
		WindowFrame->SetLayoutWidth(static_cast<float>(FrameGeometry.GetLocalSize().X));
	if (bFrameWidthChanged)
	{
		Content.MarkPrepassAsDirty();
		Content.SlatePrepass(Geometry.Scale);
	}
	AcUiTextWrap::SettleLayout(*this, Content, Geometry, LayoutSettleSeeds);
	// S2: what the window sizes from its own geometry, from this paint's, after the wrap pass (a height under wrapped
	// text depends on it).
	LayoutSettleContent = &Content;
	LayoutSettleGeometry = Geometry;
	bLayoutSettleMeasurePrepassed = false;
	if (NativeSettleMeasure())
	{
		Content.MarkPrepassAsDirty();
		Content.SlatePrepass(Geometry.Scale);
	}
	LayoutSettleContent = nullptr;
	RecordSettleWatches(Content, Geometry);
	LayoutSettleCanvas = Canvas;
	LayoutSettleFrame = HudResizableRoot != nullptr
		? FVector2D(HudResizableRoot->GetWidthOverride(), HudResizableRoot->GetHeightOverride()) : FVector2D::ZeroVector;
	++LayoutSettleCount;
	LastLayoutSettleSeconds = FPlatformTime::Seconds() - Start;
}

bool UAcHudPanel::FindSettleFrameGeometry(FGeometry& OutGeometry)
{
	return HudLayoutRoot && FindSettleGeometry(*HudLayoutRoot, OutGeometry);
}

bool UAcHudPanel::FindSettleGeometry(const UWidget& Widget, FGeometry& OutGeometry)
{
	const TSharedPtr<SWidget> Target = Widget.GetCachedWidget();
	if (!LayoutSettleContent || !Target.IsValid())
	{
		return false;
	}
	if (!bLayoutSettleMeasurePrepassed)
	{
		// What changed since the window's prepass (this frame's NativeTick, an earlier lookup's change) lays out first.
		LayoutSettleContent->MarkPrepassAsDirty();
		LayoutSettleContent->SlatePrepass(LayoutSettleGeometry.Scale);
		bLayoutSettleMeasurePrepassed = true;
	}
	if (!LayoutSettleWatches.ContainsByPredicate([&Widget](const FAcUiLayoutSettleWatch& Watch)
		{
			return Watch.Widget.Get() == &Widget;
		}))
	{
		LayoutSettleWatches.Add({&Widget, FVector2D::ZeroVector});
	}
	return AcUiTextWrap::FindArrangedGeometry(*LayoutSettleContent, LayoutSettleGeometry, *Target, OutGeometry);
}

bool UAcHudPanel::HasSettleWatchMoved()
{
	bool bMoved = false;
	for (int32 Index = LayoutSettleWatches.Num() - 1; Index >= 0; --Index)
	{
		FAcUiLayoutSettleWatch& Watch = LayoutSettleWatches[Index];
		const UWidget* Widget = Watch.Widget.Get();
		if (!Widget)
		{
			LayoutSettleWatches.RemoveAtSwap(Index);
			continue;
		}
		const TSharedPtr<SWidget> Slate = Widget->GetCachedWidget();
		if (!Slate.IsValid())
		{
			continue;
		}
		// A new painted size the last pass did not lay out. Only a change counts: a size the pass and the paint
		// disagree on for good runs no pass every frame.
		const FVector2D Painted(Slate->GetPaintSpaceGeometry().GetLocalSize());
		bMoved |= !Painted.Equals(Watch.Painted, 0.5) && !Painted.Equals(Watch.Size, 0.5);
		Watch.Painted = Painted;
	}
	return bMoved;
}

void UAcHudPanel::RecordSettleWatches(const SWidget& Content, const FGeometry& Geometry)
{
	for (FAcUiLayoutSettleWatch& Watch : LayoutSettleWatches)
	{
		const UWidget* Widget = Watch.Widget.Get();
		const TSharedPtr<SWidget> Slate = Widget ? Widget->GetCachedWidget() : nullptr;
		FGeometry Arranged;
		if (Slate.IsValid() && AcUiTextWrap::FindArrangedGeometry(Content, Geometry, *Slate, Arranged))
		{
			Watch.Size = FVector2D(Arranged.GetLocalSize());
		}
		else if (Slate.IsValid())
		{
			// Not laid out this paint (collapsed): its last paint's size is no change.
			Watch.Size = FVector2D(Slate->GetPaintSpaceGeometry().GetLocalSize());
		}
	}
}

#include "AcRetailTooltipDisplay.h"

#include "AcBridgeSubsystem.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Widget.h"
#include "Engine/World.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Templates/TypeHash.h"
#include "Widgets/SWidget.h"

static void RepaintTooltipOwner(UWidget& Widget)
{
	if (const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget())
	{
		Slate->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

static UAcRetailUiDomain* FindTooltipHost(const UWidget& Widget)
{
	const UWorld* World = Widget.GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcRetailUiDomain* Host = Bridge ? Bridge->GetDomain<UAcRetailUiDomain>() : nullptr;
	return Host && Host->IsOnHost(Widget) ? Host : nullptr;
}

void FAcRetailTooltipDisplay::Publish(UWidget& Widget)
{
	UAcRetailUiDomain* Host = bShown && PointerPosition ? FindTooltipHost(Widget) : nullptr;
	if (PublishedHost.IsValid() && PublishedHost.Get() != Host)
	{
		PublishedHost->HideTooltip(Widget);
	}
	PublishedHost = Host;
	if (Host)
	{
		Host->ShowTooltip(Widget, Brush, *PointerPosition);
	}
	RepaintTooltipOwner(Widget);
}

void FAcRetailTooltipDisplay::Show(UWidget& Widget, bool bShow)
{
	if (bShow != bShown)
	{
		bShown = bShow;
		Publish(Widget);
	}
}

void FAcRetailTooltipDisplay::TrackPointer(UWidget& Widget, const FVector2D& ScreenPosition, double Now)
{
	if (PointerPosition && *PointerPosition == ScreenPosition)
	{
		return;
	}
	PointerPosition = ScreenPosition;
	// A shown tooltip follows the pointer; until one shows, the rest counts from the last move (CheckTooltip's
	// last-mouse-move time).
	if (bShown)
	{
		Publish(Widget);
	}
	else
	{
		HoverStarted = Now;
	}
}

void FAcRetailTooltipDisplay::Reset(UWidget& Widget)
{
	PointerPosition.Reset();
	HoveredOwner = 0;
	Show(Widget, false);
}

void FAcRetailTooltipDisplay::ClearTemplates(UWidget& Widget)
{
	Reset(Widget);
	Templates.Reset();
	ShownTemplate = nullptr;
	ShownText.Reset();
	Brush = FSlateBrush();
}

void FAcRetailTooltipDisplay::Update(UWidget& Widget, uint64 Owner, const FString& Text,
	IAcOriginalViewRetailWindow* Template, uint32 TextElementId, double HoverDelay, double Now)
{
	if (!PointerPosition || !Template || Text.IsEmpty())
	{
		Owner = 0;
	}
	if (Owner != HoveredOwner)
	{
		// Another element under the pointer (SwitchMouseOver): the old tooltip goes and the rest starts again.
		HoveredOwner = Owner;
		HoverStarted = Now;
		Show(Widget, false);
	}
	const double Elapsed = Now - HoverStarted;
	if (HoveredOwner == 0 || Elapsed < HoverDelay || Elapsed >= HoverDelay + VisibleDuration)
	{
		Show(Widget, false);
		return;
	}
	if (Template != ShownTemplate || !ShownText.Equals(Text, ESearchCase::CaseSensitive))
	{
		// New text (SetTooltip on the owner) lays the template out again in place.
		ShownTemplate = nullptr;
		ShownText.Reset();
		if (!Template->SetTooltipText(TextElementId, Text))
		{
			Show(Widget, false);
			return;
		}
		ShownTemplate = Template;
		ShownText = Text;
		Brush = Template->GetBrush();
		if (bShown)
		{
			Publish(Widget);
		}
	}
	Show(Widget, Brush.GetResourceObject() != nullptr);
}

void FAcRetailTooltipDisplay::UpdateFromWindow(UWidget& Widget, const IAcOriginalViewRetailWindow* Window, double Now)
{
	FAcRetailTooltip Found;
	const bool bFound = Window && Window->FindPointerTooltip(Found);
	IAcOriginalViewRetailWindow* Template = bFound
		? FindTemplate(*Window, Found.TemplateLayoutId, Found.TemplateElementId) : nullptr;
	// The owner is its element where it shows: the next slot of a list is another owner.
	const uint64 Owner = bFound ? (static_cast<uint64>(Found.OwnerElementId) << 32 |
		HashCombineFast(GetTypeHash(Found.OwnerBox.Min), GetTypeHash(Found.OwnerBox.Max))) | 1u : 0u;
	Update(Widget, Owner, Found.Text, Template, 0u, Found.HoverDelay ? *Found.HoverDelay : DefaultHoverDelay, Now);
}

void FAcRetailTooltipDisplay::UpdateWorld(UWidget& Widget, uint32 ObjectId, const FString& Name,
	IAcOriginalViewRetailWindow* Template, const FVector2D& ScreenPosition, bool bPointerPressed, bool bItemDrag,
	bool bPosed, double Now)
{
	if (!bItemDrag && bPointerPressed)
	{
		WorldPressedAt = ScreenPosition;
	}
	if (!bItemDrag && WorldPressedAt && *WorldPressedAt == ScreenPosition)
	{
		Reset(Widget);
		return;
	}
	WorldPressedAt.Reset();
	// Switching between a held drag and ordinary hover starts a new display interval, even over the same object.
	const uint64 Owner = static_cast<uint64>(ObjectId) << 1u | static_cast<uint64>(bItemDrag);
	TrackPointer(Widget, ScreenPosition, Now);
	Update(Widget, ObjectId ? Owner : 0u, Name, Template, 0u, bItemDrag || bPosed ? 0.0 : DefaultHoverDelay, Now);
}

void FAcRetailTooltipDisplay::ResetWorld(UWidget& Widget)
{
	WorldPressedAt.Reset();
	Reset(Widget);
}

IAcOriginalViewRetailWindow* FAcRetailTooltipDisplay::FindTemplate(const IAcOriginalViewRetailWindow& Window,
	uint32 LayoutId, uint32 RootKey)
{
	const TPair<uint32, uint32> Key(LayoutId, RootKey);
	if (const TSharedPtr<IAcOriginalViewRetailWindow>* Kept = Templates.Find(Key))
	{
		return Kept->Get();
	}
	// A template that does not build is kept as none, so it is not asked for again every frame.
	return Templates.Add(Key, Window.CreateTooltipWindow(LayoutId, RootKey)).Get();
}

FVector2D FAcRetailTooltipDisplay::Place(const FVector2D& Pointer, const FVector2D& Size, const FVector2D& ViewportMin,
	const FVector2D& ViewportMax, double Offset)
{
	const FVector2D Desired = Pointer + FVector2D(Offset);
	const FVector2D Maximum = ViewportMax - Size;
	return FVector2D(FMath::Clamp(Desired.X, ViewportMin.X, FMath::Max(ViewportMin.X, Maximum.X)),
		FMath::Clamp(Desired.Y, ViewportMin.Y, FMath::Max(ViewportMin.Y, Maximum.Y)));
}

int32 FAcRetailTooltipDisplay::Paint(const UWidget& Widget, const FGeometry& AllottedGeometry,
	FSlateWindowElementList& OutDrawElements, int32 LayerId) const
{
	// On the host the host draws it, over every window.
	if (!bShown || !PointerPosition || PublishedHost.IsValid())
	{
		return LayerId;
	}
	// One texel per screen pixel, in the widget's own units; the pointer and the viewport share desktop coordinates.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(&Widget);
	const double Units = Scale > 0.0f ? 1.0 / Scale : 1.0;
	const FGeometry& Own = Widget.GetCachedGeometry();
	const FGeometry Viewport = UWidgetLayoutLibrary::GetViewportWidgetGeometry(&Widget);
	const FVector2D Size = Brush.ImageSize * Units;
	const FVector2D Minimum = Own.AbsoluteToLocal(Viewport.GetAbsolutePosition());
	const FVector2D Maximum = Own.AbsoluteToLocal(Viewport.LocalToAbsolute(Viewport.GetLocalSize()));
	const FVector2D Corner = Place(Own.AbsoluteToLocal(*PointerPosition), Size, Minimum, Maximum, PointerOffset * Units);
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
		AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(Corner)), &Brush);
	return LayerId + 1;
}

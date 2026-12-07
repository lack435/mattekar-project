#include "AcOriginalViewRetailArt.h"

#include "AcCore/AcUiLayoutState.h"
#include "AcRetailUiDomain.h"

FIntRect AcFindGameplayWindowBox(const AcCore::FUiGameplayWindow& Window, const FIntPoint& ScreenPixels)
{
	FIntRect Box(Window.Box.Left, Window.Box.Top, Window.Box.Right, Window.Box.Bottom);
	if (Window.ElementId == AcRetailUiWindow::SmartBox)
	{
		// The 3D view is anchored to every edge, so it fills the screen. Its DAT maximum (3000 pixels, enough for the
		// screens of its day) cut it short of a wider one, an ultrawide fullscreen viewport (#7091).
		Box.Max.X = FMath::Max(Box.Max.X, ScreenPixels.X);
		Box.Max.Y = FMath::Max(Box.Max.Y, ScreenPixels.Y);
	}
	return Box;
}

TSharedPtr<IAcOriginalViewRetailWindow> AcCreateSmartBoxFrame(const TSharedRef<FAcRetailUiLibrary>& Library,
	const FIntPoint& Size, const FIntRect& VisiblePixels)
{
	constexpr uint32 SmartBoxLayout = 0x2100000Fu;
	constexpr uint32 SmartBoxRoot = 0x10000037u;
	constexpr uint32 ResizeBarType = 9;
	const AcCore::FUiLayoutDat* Layout = Library->FindLayout(SmartBoxLayout);
	const AcCore::FUiLayoutElement* Root = Layout ? FindRetailWindowRoot(*Layout, SmartBoxRoot) : nullptr;
	if (!Root)
	{
		return nullptr;
	}

	FAcRetailWindowSource Source;
	Source.Root = *Root;
	std::erase_if(Source.Root.Children, [](const AcCore::FUiLayoutElement& Child)
	{
		return Child.Type != ResizeBarType;
	});
	// The frame takes the 3D view's size. Its root's DAT maximum (3000 x 2000 pixels) would hold the border short of a
	// larger 3D view, as the view itself is not held (#7091).
	constexpr uint32 PropertyMaxHeight = 0x3C;
	constexpr uint32 PropertyMaxWidth = 0x3D;
	for (AcCore::FUiLayoutProperty& Property : Source.Root.BaseState.Properties)
	{
		if (Property.Name == PropertyMaxWidth)
		{
			Property.Word = FMath::Max(Property.Word, static_cast<uint32>(FMath::Max(Size.X, 0)));
		}
		else if (Property.Name == PropertyMaxHeight)
		{
			Property.Word = FMath::Max(Property.Word, static_cast<uint32>(FMath::Max(Size.Y, 0)));
		}
	}
	Source.LayoutWidth = Layout->DisplayWidth;
	Source.LayoutHeight = Layout->DisplayHeight;
	Source.RasterCrop = VisiblePixels;
	const TSharedRef<FAcRetailWindow> Frame = MakeShared<FAcRetailWindow>(MoveTemp(Source),
		Library->MakeResources(), Library);
	if (!Frame->IsBuilt())
	{
		return nullptr;
	}
	Frame->ResizeRoot(Size);
	Frame->SetWindowLocked(false);
	return Frame;
}

bool FAcRetailWindow::InspectPanel(AcCore::FUiPanelInspection& OutInspection) const
{
	if (!bBuilt)
	{
		return false;
	}
	OutInspection = Panel.InspectElements();
	return true;
}

void FAcRetailWindow::MoveElementTo(uint32 ElementId, const FIntPoint& Position)
{
	if (const FIntPoint* Last = Positions.Find(ElementId); Last && *Last == Position)
	{
		return;
	}
	Positions.Add(ElementId, Position);
	bDirty |= bBuilt && Panel.MoveElementTo(ElementId, Position.X, Position.Y);
}

void FAcRetailWindow::ResizeElement(uint32 ElementId, const FIntPoint& Size)
{
	if (const FIntPoint* Last = Sizes.Find(ElementId); (Last && *Last == Size) || Size.X <= 0 || Size.Y <= 0)
	{
		return;
	}
	Sizes.Add(ElementId, Size);
	// A list lays out its entries for its box when it fills, so a window holding lists is built afresh at the new size.
	if (bBuilt)
	{
		Rebuild();
	}
}

void FAcRetailWindow::AddTemplateChild(uint32 ParentId, uint32 TemplateLayoutId, uint32 TemplateKey, uint32 ElementId,
	const FIntRect& Box)
{
	const auto IsElement = [ElementId](const FTemplateChild& Child) { return Child.ElementId == ElementId; };
	if (TemplateChildren.ContainsByPredicate(IsElement))
	{
		return;
	}
	const FTemplateChild& Child = TemplateChildren.Add_GetRef({ParentId, TemplateLayoutId, TemplateKey, ElementId, Box});
	bDirty |= bBuilt && ApplyTemplateChild(Child);
}

bool FAcRetailWindow::ApplyTemplateChild(const FTemplateChild& Child)
{
	const AcCore::FUiLayoutElement* Template =
		Source.FindTemplate ? Source.FindTemplate(Child.TemplateLayoutId, Child.TemplateKey) : nullptr;
	return Template && Panel.AddTemplateChild(Child.ParentId, *Template, Child.ElementId, Child.Box.Min.X,
		Child.Box.Min.Y, Child.Box.Width(), Child.Box.Height());
}

bool FAcRetailWindow::ResizeRoot(const FIntPoint& Size)
{
	if (Size == FIntPoint::ZeroValue)
	{
		if (!RootSize)
		{
			return false;
		}
		// Back to the layout's own size: the panel is built afresh at it and every edit replayed.
		RootSize.Reset();
		Rebuild();
		bDirty = true;
		return true;
	}
	if ((RootSize && *RootSize == Size) || Size.X <= 0 || Size.Y <= 0)
	{
		return false;
	}
	RootSize = Size;
	if (!Lists.IsEmpty() || !TextLists.IsEmpty() || !LayoutLists.IsEmpty())
	{
		// An item list lays out its places for its view when it fills (a strip's empty places, its scrollbar's
		// range), so a window holding lists is built afresh at the new size and its lists fill again.
		Rebuild();
		bDirty = true;
		return true;
	}
	// The root's own limits clamp it; its children re-anchor to the new box (re/wire/ui-panels.md).
	if (bBuilt && Panel.ResizeRoot(Size.X, Size.Y))
	{
		bDirty = true;
		// Re-anchoring starts from the layout's boxes: an element code moved or sized keeps its place and size in its
		// parent, as a rebuild replays them (the map's markers, #5403).
		for (const TPair<uint32, FIntPoint>& Edit : Positions)
		{
			Panel.MoveElementTo(Edit.Key, Edit.Value.X, Edit.Value.Y);
		}
		for (const TPair<uint32, FIntPoint>& Edit : Sizes)
		{
			Panel.ResizeElement(Edit.Key, Edit.Value.X, Edit.Value.Y);
		}
	}
	return true;
}

#include "AcOriginalViewRetailArt.h"

AcCore::FUiItemIconSource ToRetailItemIcon(const FAcOriginalViewItemSlot& Slot, bool bDrawBackdrop)
{
	return {Slot.Icon, Slot.Underlay, Slot.Overlay, Slot.ItemType, Slot.Effects, Slot.bIsPlayer, Slot.bSpell,
		Slot.SpellPowerLevel, Slot.SpellBitfield, bDrawBackdrop};
}

void FAcRetailWindow::SetElementItemIcon(uint32 ElementId, const FAcOriginalViewItemSlot& Slot)
{
	if (const FAcOriginalViewItemSlot* Last = ElementItemIcons.Find(ElementId); Last && *Last == Slot)
	{
		return;
	}
	ImageOverrides.Remove(ElementId);
	ElementItemIcons.Add(ElementId, Slot);
	ApplyElementItemIcon(ElementId, Slot);
}

void FAcRetailWindow::ApplyElementItemIcon(uint32 ElementId, const FAcOriginalViewItemSlot& Slot)
{
	const AcCore::FUiSurface* Surface = Slot.bHasItem && Source.FindItemIcon
		? Source.FindItemIcon(ToRetailItemIcon(Slot, false)) : nullptr;
	bDirty |= bBuilt && Panel.SetImageOverride(ElementId, Surface, AcCore::EUiBlitMode::BlendColor);
}

void FAcRetailWindow::SetImage(uint32 ElementId, uint32 SurfaceId, EAcRetailImageColor Mode, uint32 Color)
{
	const bool bReplacesItemIcon = ElementItemIcons.Remove(ElementId) != 0;
	FImageOverride& Override = ImageOverrides.FindOrAdd(ElementId);
	if (!bReplacesItemIcon && Override.SurfaceId == SurfaceId && Override.Mode == Mode && Override.Color == Color)
	{
		return;
	}
	Override.SurfaceId = SurfaceId;
	Override.Mode = Mode;
	Override.Color = Color;
	const AcCore::FUiSurface* SourceImage = Resources.FindImage ? Resources.FindImage(SurfaceId) : nullptr;
	Override.Surface = SourceImage ? MakeUnique<AcCore::FUiSurface>(*SourceImage) : nullptr;
	if (Override.Surface && Mode != EAcRetailImageColor::Original)
	{
		for (uint32& Pixel : Override.Surface->Pixels)
		{
			if (Mode == EAcRetailImageColor::ReplaceOpaqueBlack)
			{
				if (Pixel == 0xFF000000u)
				{
					Pixel = Color;
				}
			}
			else
			{
				uint32 Result = Pixel & 0xFF000000u;
				for (const uint32 Shift : {0u, 8u, 16u})
				{
					Result |= ((((Pixel >> Shift) & 0xFFu) * ((Color >> Shift) & 0xFFu)) / 255) << Shift;
				}
				Pixel = Result;
			}
		}
	}
	bDirty |= bBuilt && Panel.SetImageOverride(ElementId, Override.Surface.Get());
}

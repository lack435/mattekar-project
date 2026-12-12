#include "AcCore/AcUiItemIcon.h"

#include "AcCore/AcUiCanvas.h"
#include <algorithm>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t IconSize = 32;
	static constexpr uint32_t ContainerItemType = 0x200;
	static constexpr uint32_t OpaqueWhite = 0xFFFFFFFFu;
	static constexpr uint32_t FormatA8R8G8B8 = 21;

	// One more than the index of the lowest set bit, or 0 when no bit is set.
	static uint32_t GetLowestBitValue(uint32_t Bits)
	{
		for (uint32_t Bit = 0; Bit < 32; ++Bit)
		{
			if (Bits & (1u << Bit))
			{
				return Bit + 1;
			}
		}
		return 0;
	}

	// A plain blit: the source's top-left corner onto the canvas's, as far as both reach.
	static void Blit(FUiCanvas& Canvas, const FUiSurface* Source, EUiBlitMode Mode)
	{
		if (!Source || Source->Kind != EUiSurfaceKind::Pixels || Source->Pixels.empty())
		{
			return;
		}
		const FUiRect Shared{0, 0, static_cast<int32_t>(std::min(Source->Width, Canvas.Width)),
			static_cast<int32_t>(std::min(Source->Height, Canvas.Height))};
		DrawUiImage(Canvas, Shared, Shared, *Source, 0, 0, Mode, 0xFF);
	}

	static constexpr uint32_t SpellReversedBit = 0x10;
	static constexpr uint32_t SpellSelfTargetedBit = 0x8;
	static constexpr uint32_t SpellFellowshipBit = 0x2000;
	static constexpr uint32_t SpellReversedBorder = 1;
	static constexpr uint32_t SpellBorder = 2;
	static constexpr uint32_t SpellSelfTargetedMark = 3;
	static constexpr uint32_t SpellFellowshipMark = 4;

	// Every opaque white pixel takes the same pixel of Fill.
	static void ReplaceWhite(FUiCanvas& Canvas, const FUiSurface* Fill)
	{
		if (!Fill || Fill->Kind != EUiSurfaceKind::Pixels || Fill->Width < Canvas.Width || Fill->Height < Canvas.Height
			|| Fill->Pixels.size() < static_cast<size_t>(Fill->Width) * Fill->Height)
		{
			return;
		}
		for (uint32_t Y = 0; Y < Canvas.Height; ++Y)
		{
			for (uint32_t X = 0; X < Canvas.Width; ++X)
			{
				uint32_t& Pixel = Canvas.Pixels[Y * Canvas.Width + X];
				if (Pixel == OpaqueWhite)
				{
					Pixel = Fill->Pixels[static_cast<size_t>(Y) * Fill->Width + X];
				}
			}
		}
	}

	static FUiSurface ComposeSpellIcon(const FUiItemIconSource& Spell, const FUiItemIconArt& Art)
	{
		const auto FindEnumImage = [&](uint32_t Category, uint32_t Value) -> const FUiSurface*
		{
			return Art.FindEnumImage ? Art.FindEnumImage(Category, Value) : nullptr;
		};
		FUiCanvas Canvas{IconSize, IconSize, std::vector<uint32_t>(IconSize * IconSize, 0)};
		Blit(Canvas, FindEnumImage(UiSpellBackdropCategory, Spell.SpellPowerLevel), EUiBlitMode::Normal);
		Blit(Canvas, Spell.Icon && Art.FindImage ? Art.FindImage(Spell.Icon) : nullptr, EUiBlitMode::BlendAll);
		ReplaceWhite(Canvas, FindEnumImage(UiSpellMarkCategory,
			(Spell.SpellBitfield & SpellReversedBit) ? SpellReversedBorder : SpellBorder));
		const uint32_t Mark = (Spell.SpellBitfield & SpellFellowshipBit) ? SpellFellowshipMark
			: (Spell.SpellBitfield & SpellSelfTargetedBit) ? SpellSelfTargetedMark : 0;
		if (Mark)
		{
			Blit(Canvas, FindEnumImage(UiSpellMarkCategory, Mark), EUiBlitMode::BlendAll);
		}
		FUiSurface Composed;
		Composed.Width = IconSize;
		Composed.Height = IconSize;
		Composed.Format = FormatA8R8G8B8;
		Composed.Pixels = std::move(Canvas.Pixels);
		return Composed;
	}

	static const FUiSurface* FindIconImage(const FUiItemIconArt& Art, uint32_t Id)
	{
		return Id && Art.FindImage ? Art.FindImage(Id) : nullptr;
	}

	static const FUiSurface* FindIconEnumImage(const FUiItemIconArt& Art, uint32_t Category, uint32_t Value)
	{
		return Art.FindEnumImage ? Art.FindEnumImage(Category, Value) : nullptr;
	}

	// The effect art whose pixels take the front layer's opaque white: the effects' lowest bit's, else the fallback's.
	static const FUiSurface* FindItemEffectImage(const FUiItemIconSource& Item, const FUiItemIconArt& Art)
	{
		const FUiSurface* Effect = FindIconEnumImage(Art, UiItemEffectCategory, GetLowestBitValue(Item.Effects));
		return Effect ? Effect : FindIconEnumImage(Art, UiItemEffectCategory, UiItemFallbackEnumValue);
	}

	static FUiSurface ToIconSurface(FUiCanvas&& Canvas)
	{
		FUiSurface Surface;
		Surface.Width = IconSize;
		Surface.Height = IconSize;
		Surface.Format = FormatA8R8G8B8;
		Surface.Pixels = std::move(Canvas.Pixels);
		return Surface;
	}

	static FUiSurface ComposeItemFront(const FUiItemIconSource& Item, const FUiItemIconArt& Art)
	{
		const FUiSurface* Icon = Item.bIsPlayer ? FindIconEnumImage(Art, UiPackIconCategory, UiPackIconValue)
			: FindIconImage(Art, Item.Icon);

		// The front layer (retail's drag icon): the icon, its overlay, and the effect art wherever
		// the result is opaque white.
		FUiCanvas Front{IconSize, IconSize, std::vector<uint32_t>(IconSize * IconSize, 0)};
		Blit(Front, Icon, EUiBlitMode::Normal);
		Blit(Front, FindIconImage(Art, Item.Overlay), EUiBlitMode::BlendAll);
		ReplaceWhite(Front, FindItemEffectImage(Item, Art));
		return ToIconSurface(std::move(Front));
	}

	FUiSurface ComposeUiItemOverlay(const FUiItemIconSource& Item, const FUiItemIconArt& Art)
	{
		FUiCanvas Front{IconSize, IconSize, std::vector<uint32_t>(IconSize * IconSize, 0)};
		Blit(Front, FindIconImage(Art, Item.Overlay), EUiBlitMode::BlendAll);
		ReplaceWhite(Front, FindItemEffectImage(Item, Art));
		return ToIconSurface(std::move(Front));
	}

	FUiSurface ComposeUiDragIcon(const FUiItemIconSource& Item, const FUiItemIconArt& Art)
	{
		return Item.bSpell ? ComposeSpellIcon(Item, Art) : ComposeItemFront(Item, Art);
	}

	FUiSurface ComposeUiItemIcon(const FUiItemIconSource& Item, const FUiItemIconArt& Art)
	{
		if (Item.bSpell)
		{
			return ComposeSpellIcon(Item, Art);
		}
		// The player's slot is the main pack: the pack icon on the container backdrop.
		const uint32_t ItemType = Item.bIsPlayer ? ContainerItemType : Item.ItemType;
		const uint32_t BackdropValue = GetLowestBitValue(ItemType);
		const FUiSurface* Backdrop = Item.bDrawBackdrop ? FindIconEnumImage(Art, UiItemBackdropCategory,
			BackdropValue ? BackdropValue : UiItemFallbackEnumValue) : nullptr;

		// The icon: the type's backdrop, the underlay, then the front layer, each blended by colour
		// so the backdrop's alpha stays the icon's alpha.
		FUiCanvas Back{IconSize, IconSize, std::vector<uint32_t>(IconSize * IconSize, 0)};
		const EUiBlitMode OverlayMode = Item.bDrawBackdrop ? EUiBlitMode::BlendColor : EUiBlitMode::BlendAll;
		Blit(Back, Backdrop, EUiBlitMode::Normal);
		Blit(Back, FindIconImage(Art, Item.Underlay), OverlayMode);
		const FUiSurface FrontSurface = ComposeItemFront(Item, Art);
		Blit(Back, &FrontSurface, OverlayMode);

		FUiSurface Composed;
		Composed.Width = IconSize;
		Composed.Height = IconSize;
		Composed.Format = FormatA8R8G8B8;
		Composed.Pixels = std::move(Back.Pixels);
		return Composed;
	}
}

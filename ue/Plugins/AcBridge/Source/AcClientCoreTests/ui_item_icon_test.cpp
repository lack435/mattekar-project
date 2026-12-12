#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiItemIcon.h"

#include <cassert>
#include <cstdint>
#include <map>
#include <utility>

using AcCore::ComposeUiItemIcon;
using AcCore::FUiItemIconArt;
using AcCore::FUiItemIconSource;
using AcCore::FUiSurface;

static constexpr uint32_t Clear = 0x00000000u;
static constexpr uint32_t White = 0xFFFFFFFFu;
static constexpr uint32_t Red = 0xFFFF0000u;
static constexpr uint32_t Blue = 0xFF0000FFu;
static constexpr uint32_t Green = 0xFF00FF00u;
static constexpr uint32_t Grey = 0xFF808080u;
static constexpr uint32_t Dark = 0x80101010u;

static FUiSurface Solid(uint32_t Color)
{
	FUiSurface Surface;
	Surface.Width = 32;
	Surface.Height = 32;
	Surface.Format = 21;
	Surface.Pixels.assign(32 * 32, Color);
	return Surface;
}

static uint32_t At(const FUiSurface& Surface, uint32_t X, uint32_t Y)
{
	return Surface.Pixels[size_t{Y} * Surface.Width + X];
}

struct FArt
{
	std::map<uint32_t, FUiSurface> Images;
	std::map<std::pair<uint32_t, uint32_t>, FUiSurface> Enums;
	FUiItemIconArt Get() const
	{
		FUiItemIconArt Art;
		Art.FindImage = [this](uint32_t Id) -> const FUiSurface*
		{
			const auto Found = Images.find(Id);
			return Found == Images.end() ? nullptr : &Found->second;
		};
		Art.FindEnumImage = [this](uint32_t Category, uint32_t Value) -> const FUiSurface*
		{
			const auto Found = Enums.find({Category, Value});
			return Found == Enums.end() ? nullptr : &Found->second;
		};
		return Art;
	}
};

int main()
{
	FArt Art;
	// An icon whose left half is transparent and right half opaque white, and an overlay with
	// one red pixel in the corner.
	FUiSurface Icon = Solid(Clear);
	for (uint32_t Y = 0; Y < 32; ++Y)
	{
		for (uint32_t X = 16; X < 32; ++X)
		{
			Icon.Pixels[Y * 32 + X] = White;
		}
	}
	Art.Images[0x06000010u] = Icon;
	FUiSurface Overlay = Solid(Clear);
	Overlay.Pixels[0] = Red;
	Art.Images[0x06000011u] = Overlay;
	// Backdrops by the type's lowest bit plus one (armour, 2: grey; containers, 10: dark and
	// half transparent; no type, the fallback 0x21: grey too), effects likewise (magical, 1: blue;
	// the fallback 0x21 keeps white).
	Art.Enums[{AcCore::UiItemBackdropCategory, 2}] = Solid(Grey);
	Art.Enums[{AcCore::UiItemBackdropCategory, 10}] = Solid(Dark);
	Art.Enums[{AcCore::UiItemBackdropCategory, AcCore::UiItemFallbackEnumValue}] = Solid(Grey);
	Art.Enums[{AcCore::UiItemEffectCategory, 1}] = Solid(Blue);
	Art.Enums[{AcCore::UiItemEffectCategory, AcCore::UiItemFallbackEnumValue}] = Solid(White);
	Art.Enums[{AcCore::UiPackIconCategory, AcCore::UiPackIconValue}] = Icon;

	// Armour with a magical effect: the backdrop shows through the icon's transparent half, the
	// effect art replaces its opaque white, and the overlay sits on top.
	FUiItemIconSource Armour;
	Armour.Icon = 0x06000010u;
	Armour.Overlay = 0x06000011u;
	Armour.ItemType = 0x6;
	Armour.Effects = 0x5;
	const FUiSurface Magical = ComposeUiItemIcon(Armour, Art.Get());
	assert(Magical.Width == 32 && Magical.Height == 32);
	assert(At(Magical, 0, 0) == Red);
	assert(At(Magical, 1, 0) == Grey && At(Magical, 15, 31) == Grey);
	assert(At(Magical, 16, 0) == Blue && At(Magical, 31, 31) == Blue);

	// A list row supplies its own backdrop, so only the item and its effects cover it.
	Armour.bDrawBackdrop = false;
	const FUiSurface RowIcon = ComposeUiItemIcon(Armour, Art.Get());
	assert(At(RowIcon, 0, 0) == Red && At(RowIcon, 1, 0) == Clear && At(RowIcon, 31, 31) == Blue);

	// The drag carries the front surface, leaving the slot's underlay behind.
	Art.Images[0x06000012u] = Solid(Green);
	Armour.Underlay = 0x06000012u;
	const FUiSurface LayeredRow = ComposeUiItemIcon(Armour, Art.Get());
	const FUiSurface Dragged = AcCore::ComposeUiDragIcon(Armour, Art.Get());
	assert(At(LayeredRow, 1, 0) == Green && At(Dragged, 1, 0) == Clear);
	assert(At(Dragged, 0, 0) == Red && At(Dragged, 31, 31) == Blue);

	// The overlay as its own layer (an Aetheria's level digit): its opaque white takes the effect art, its outline
	// and its transparent pixels stay, and the icon under it is not part of it.
	FUiSurface Digit = Solid(Clear);
	Digit.Pixels[2] = White;
	Digit.Pixels[3] = 0xFF000000u;
	Art.Images[0x06000013u] = Digit;
	FUiItemIconSource Leveled;
	Leveled.Icon = 0x06000010u;
	Leveled.Overlay = 0x06000013u;
	Leveled.Effects = 0x1;
	const FUiSurface LevelDigit = AcCore::ComposeUiItemOverlay(Leveled, Art.Get());
	assert(At(LevelDigit, 2, 0) == Blue && At(LevelDigit, 3, 0) == 0xFF000000u);
	assert(At(LevelDigit, 0, 0) == Clear && At(LevelDigit, 31, 31) == Clear);
	assert(At(AcCore::ComposeUiDragIcon(Leveled, Art.Get()), 2, 0) == Blue);

	// No type and no effect fall back to value 0x21 in both maps; the white stays white.
	FUiItemIconSource Plain;
	Plain.Icon = 0x06000010u;
	const FUiSurface Untyped = ComposeUiItemIcon(Plain, Art.Get());
	assert(At(Untyped, 0, 0) == Grey && At(Untyped, 31, 0) == White);

	// The player's slot is the main pack: the pack icon on the container backdrop, whose alpha
	// the icon keeps.
	FUiItemIconSource Player;
	Player.Icon = 0x06000011u;
	Player.ItemType = 0x10;
	Player.bIsPlayer = true;
	const FUiSurface Pack = ComposeUiItemIcon(Player, Art.Get());
	assert(At(Pack, 0, 0) == Dark);
	assert(At(Pack, 31, 0) == 0x80FFFFFFu);

	// Missing art leaves the transparent surface.
	const FUiSurface Nothing = ComposeUiItemIcon(Plain, FUiItemIconArt{});
	assert(At(Nothing, 0, 0) == Clear && At(Nothing, 31, 31) == Clear);

	// A spell: its power level's backdrop shows through the icon's transparent half, the border colour (a reversed
	// spell's own) replaces the icon's white, and the corner mark (self-targeted) goes on top.
	Art.Enums[{AcCore::UiSpellBackdropCategory, 3}] = Solid(Grey);
	Art.Enums[{AcCore::UiSpellMarkCategory, 1}] = Solid(Green);
	Art.Enums[{AcCore::UiSpellMarkCategory, 2}] = Solid(Blue);
	Art.Enums[{AcCore::UiSpellMarkCategory, 3}] = Overlay;
	FUiItemIconSource Spell;
	Spell.bSpell = true;
	Spell.Icon = 0x06000010u;
	Spell.SpellPowerLevel = 3;
	const FUiSurface Plainly = ComposeUiItemIcon(Spell, Art.Get());
	assert(At(Plainly, 0, 0) == Grey && At(Plainly, 31, 0) == Blue);
	Spell.SpellBitfield = 0x10 | 0x8;
	const FUiSurface Reversed = ComposeUiItemIcon(Spell, Art.Get());
	assert(At(Reversed, 0, 0) == Red && At(Reversed, 1, 0) == Grey && At(Reversed, 31, 31) == Green);
	assert(AcCore::ComposeUiDragIcon(Spell, Art.Get()).Pixels == Reversed.Pixels);
	return 0;
}

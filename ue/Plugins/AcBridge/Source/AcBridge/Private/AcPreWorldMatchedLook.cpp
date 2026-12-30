#include "AcPreWorldMatchedLook.h"

#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Tuple.h"

#include <algorithm>

/** Retail's cloth dyes, by palette template. Its violet (3), navy (5), rose (11), indigo (12),
 *  red (14) and cream (17), a yellow, glare in every shade. Each heritage's tailors have nine of them; all have grey. */
namespace AcMatchedLookDye
{
	static constexpr uint8 Aqua = 1;
	static constexpr uint8 Blue = 2;
	static constexpr uint8 Brown = 4;
	static constexpr uint8 Russet = 6;
	static constexpr uint8 Green = 7;
	static constexpr uint8 Grey = 9;
	static constexpr uint8 Teal = 10;
	static constexpr uint8 Plum = 13;
	static constexpr uint8 Wine = 16;
	static constexpr uint8 Ochre = 18;
}

/** The dyes of one outfit, each one of the heritage's own. A cap takes the shirt's. */
struct FAcMatchedOutfit
{
	uint32 Heritage;
	uint8 Shirt;
	uint8 Trousers;
	uint8 Footwear;
};

static constexpr FAcMatchedOutfit MatchedOutfits[] = {
	// Aluvian: field greens, blues and leather.
	{1, AcMatchedLookDye::Green, AcMatchedLookDye::Brown, AcMatchedLookDye::Russet},
	{1, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown},
	{1, AcMatchedLookDye::Brown, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	{1, AcMatchedLookDye::Plum, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown},
	{1, AcMatchedLookDye::Russet, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	// Gharu'ndim: the colours of glass and spice.
	{2, AcMatchedLookDye::Aqua, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	{2, AcMatchedLookDye::Ochre, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	{2, AcMatchedLookDye::Wine, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	{2, AcMatchedLookDye::Teal, AcMatchedLookDye::Ochre, AcMatchedLookDye::Russet},
	{2, AcMatchedLookDye::Green, AcMatchedLookDye::Ochre, AcMatchedLookDye::Russet},
	// Sho: one deep colour over plain cloth.
	{3, AcMatchedLookDye::Ochre, AcMatchedLookDye::Brown, AcMatchedLookDye::Russet},
	{3, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	{3, AcMatchedLookDye::Russet, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown},
	{3, AcMatchedLookDye::Brown, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	// Viamontian: court colours over grey.
	{4, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{4, AcMatchedLookDye::Teal, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{4, AcMatchedLookDye::Plum, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{4, AcMatchedLookDye::Grey, AcMatchedLookDye::Teal, AcMatchedLookDye::Grey},
	{4, AcMatchedLookDye::Green, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	// Umbraen and Penumbraen: night colours.
	{5, AcMatchedLookDye::Plum, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{5, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{5, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	{5, AcMatchedLookDye::Green, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{10, AcMatchedLookDye::Plum, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{10, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{10, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	{10, AcMatchedLookDye::Brown, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	// Tumerok: hide and earth.
	{7, AcMatchedLookDye::Russet, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	{7, AcMatchedLookDye::Brown, AcMatchedLookDye::Russet, AcMatchedLookDye::Russet},
	{7, AcMatchedLookDye::Green, AcMatchedLookDye::Brown, AcMatchedLookDye::Russet},
	{7, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	// Lugian: stone and work cloth.
	{8, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown},
	{8, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	{8, AcMatchedLookDye::Brown, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	{8, AcMatchedLookDye::Russet, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown},
	// Empyrean: the old court's blues and purples.
	{9, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{9, AcMatchedLookDye::Plum, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{9, AcMatchedLookDye::Grey, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey},
	{9, AcMatchedLookDye::Brown, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown},
	// Undead: grave cloth.
	{11, AcMatchedLookDye::Grey, AcMatchedLookDye::Brown, AcMatchedLookDye::Brown},
	{11, AcMatchedLookDye::Plum, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
	{11, AcMatchedLookDye::Brown, AcMatchedLookDye::Grey, AcMatchedLookDye::Russet},
	{11, AcMatchedLookDye::Blue, AcMatchedLookDye::Grey, AcMatchedLookDye::Grey},
};

/** The part of a hair colour's shades that reads as hair: each runs from near black to a glare. Retail's blond
 *  (0x0F000B50) has none, only olive and lemon, and its purple (0x0F000B56) glows in all of them, so neither is ever
 *  rolled; the light half of its brown is a dark blond. */
struct FAcMatchedHair
{
	uint32 PaletteSet;
	float Darkest;
	float Lightest;
};

static constexpr FAcMatchedHair MatchedHair[] = {
	{0x0F000B51u, 0.10f, 0.95f}, // Brown.
	{0x0F000B52u, 0.10f, 0.35f}, // Crimson.
	{0x0F000B53u, 0.05f, 0.50f}, // Black to grey.
	{0x0F000B54u, 0.10f, 0.35f}, // Moss.
	{0x0F000B55u, 0.15f, 0.45f}, // Orange.
	{0x0F000B57u, 0.15f, 0.45f}, // Red.
	{0x0F000B58u, 0.10f, 0.35f}, // Teal.
	{0x0F000B59u, 0.15f, 0.55f}, // Blue black.
};

/** A Gear Knight's or an Olthoi's body takes the hair's colour. Its skin, ten colours of three shades each, is what sets
 *  the body off: the gears, the markings on a shell. A Gear Knight's eyes colour every other plate; an Olthoi's (0) stay
 *  as rolled. */
struct FAcMatchedShell
{
	bool bOlthoi;
	uint8 Skin;
	uint32 BodySet;
	uint32 EyePalette;
};

/** The metals among a Gear Knight's eye colours. */
static constexpr uint32 MatchedIronEyes = 0x04001F40u;
static constexpr uint32 MatchedGoldEyes = 0x04001F47u;
static constexpr uint32 MatchedBronzeEyes = 0x04001F4Bu;
static constexpr uint32 MatchedCopperEyes = 0x04001F51u;

static constexpr int32 MatchedShells = 10;
static constexpr FAcMatchedShell MatchedShell[] = {
	{false, 9, 0x0F000B38u, MatchedIronEyes}, // Gold, silver gears.
	{false, 0, 0x0F000B37u, MatchedIronEyes}, // Copper and iron.
	{false, 2, 0x0F000B38u, MatchedBronzeEyes}, // Gold and bronze.
	{false, 1, 0x0F000B36u, MatchedGoldEyes}, // Bronze and gold.
	{false, 0, 0x0F000B3Eu, MatchedIronEyes}, // Blue steel and iron.
	{false, 3, 0x0F000B3Cu, MatchedCopperEyes}, // Silver and copper.
	{true, 2, 0x0F000B37u, 0}, // Orange, brown markings.
	{true, 4, 0x0F000B36u, 0}, // Brown and red.
	{true, 0, 0x0F000B3Au, 0}, // Red and black.
	{true, 8, 0x0F000B38u, 0}, // Gold and green.
	{true, 1, 0x0F000B36u, 0}, // Brown and gold.
	{true, 5, 0x0F000B3Cu, 0}, // Pale and purple.
};

/** A run of colours on the skin row of a people with many, First to Last, that may be rolled. The saturated reds glare,
 *  and an Undead's darkest take the face with them; those are picked by hand only. */
struct FAcMatchedSkin
{
	uint32 PaletteSet;
	int32 Colors;
	int32 First;
	int32 Last;
};

static constexpr FAcMatchedSkin MatchedSkin[] = {
	{0x0F000B41u, 25, 5, 9}, // Undead: bone.
	{0x0F000B41u, 25, 12, 14}, // Teal.
	{0x0F000B41u, 25, 17, 19}, // Moss.
	{0x0F000B45u, 26, 0, 11}, // Empyrean: tan and blue.
	{0x0F000B45u, 26, 19, 25}, // Gold.
};

static void MatchSkin(const AcCore::FCreationGender& Gender, AcCore::FCharacterCreation& InOutChoice)
{
	TArray<double, TInlineAllocator<20>> Shades;
	for (const FAcMatchedSkin& Skin : MatchedSkin)
	{
		for (int32 Color = Skin.First; Skin.PaletteSet == Gender.SkinPaletteSetId && Color <= Skin.Last; ++Color)
		{
			// The middle of the colour's own part of the row, whichever way the palette is picked from it.
			Shades.Add((Color + 0.5) / Skin.Colors);
		}
	}
	if (!Shades.IsEmpty())
	{
		InOutChoice.SkinShade = Shades[FMath::RandHelper(Shades.Num())];
	}
}

static int32 MatchedHairIndex(const AcCore::FCreationGender& Gender, uint32 PaletteSet)
{
	const auto Found = std::find(Gender.HairPaletteSetIds.begin(), Gender.HairPaletteSetIds.end(), PaletteSet);
	return Found == Gender.HairPaletteSetIds.end() ? INDEX_NONE : static_cast<int32>(Found - Gender.HairPaletteSetIds.begin());
}

static void MatchHair(const AcCore::FCreationGender& Gender, AcCore::FCharacterCreation& InOutChoice)
{
	TArray<TPair<int32, const FAcMatchedShell*>> Shells;
	for (const FAcMatchedShell& Shell : MatchedShell)
	{
		const int32 Body = MatchedHairIndex(Gender, Shell.BodySet);
		if (Shell.bOlthoi == (InOutChoice.Heritage >= 12) && Body != INDEX_NONE)
		{
			Shells.Add({Body, &Shell});
		}
	}
	if (!Shells.IsEmpty())
	{
		const TPair<int32, const FAcMatchedShell*>& Pick = Shells[FMath::RandHelper(Shells.Num())];
		InOutChoice.HairColor = Pick.Key;
		InOutChoice.HairShade = FMath::FRandRange(0.2, 0.8);
		// The middle of a shade's own part of the row, whichever way the palette is picked from it.
		InOutChoice.SkinShade = (Pick.Value->Skin + (FMath::RandHelper(3) + 0.5) / 3.0) / MatchedShells;
		const auto Eyes = std::find(Gender.EyePaletteIds.begin(), Gender.EyePaletteIds.end(), Pick.Value->EyePalette);
		if (Eyes != Gender.EyePaletteIds.end())
		{
			InOutChoice.EyeColor = static_cast<int32>(Eyes - Gender.EyePaletteIds.begin());
		}
		return;
	}
	TArray<TPair<int32, const FAcMatchedHair*>> Hairs;
	for (const FAcMatchedHair& Hair : MatchedHair)
	{
		if (const int32 Color = MatchedHairIndex(Gender, Hair.PaletteSet); Color != INDEX_NONE)
		{
			Hairs.Add({Color, &Hair});
		}
	}
	if (!Hairs.IsEmpty())
	{
		const TPair<int32, const FAcMatchedHair*>& Pick = Hairs[FMath::RandHelper(Hairs.Num())];
		InOutChoice.HairColor = Pick.Key;
		InOutChoice.HairShade = FMath::FRandRange(Pick.Value->Darkest, Pick.Value->Lightest);
	}
}

/** A dye other than brown and grey is no lighter than StrongLightest: those glare in their upper half. */
static void MatchDye(const AcCore::FCharacterGenerationTables& Tables, const AcCore::FCreationGender& Gender,
	const std::vector<AcCore::FCreationClothingStyle>& Styles, uint32 Dye, double StrongLightest, AcCore::FCreationClothing& InOutClothing)
{
	if (InOutClothing.Style < 0 || InOutClothing.Style >= static_cast<int32>(Styles.size()))
	{
		return;
	}
	const std::vector<uint32> Offered = Tables.GetClothingColors(Gender, Styles[InOutClothing.Style]);
	if (std::find(Offered.begin(), Offered.end(), Dye) != Offered.end())
	{
		const bool bPlain = Dye == AcMatchedLookDye::Brown || Dye == AcMatchedLookDye::Grey;
		InOutClothing.PaletteTemplateId = Dye;
		InOutClothing.Shade = FMath::FRandRange(0.1, bPlain ? 1.0 : StrongLightest);
	}
}

void AcPreWorldMatchedLook::Match(const AcCore::FCharacterGenerationTables& Tables, AcCore::FCharacterCreation& InOutChoice)
{
	const AcCore::FCreationGender* Gender = Tables.FindGender(InOutChoice.Heritage, InOutChoice.Gender);
	if (!Gender)
	{
		return;
	}
	MatchHair(*Gender, InOutChoice);
	MatchSkin(*Gender, InOutChoice);
	TArray<const FAcMatchedOutfit*, TInlineAllocator<8>> Outfits;
	for (const FAcMatchedOutfit& Outfit : MatchedOutfits)
	{
		if (Outfit.Heritage == InOutChoice.Heritage)
		{
			Outfits.Add(&Outfit);
		}
	}
	if (Outfits.IsEmpty())
	{
		return;
	}
	// Most go bareheaded: a cap or a cowl hides the hair, or the face.
	if (FMath::RandHelper(4) != 0)
	{
		InOutChoice.Headgear = {};
	}
	const FAcMatchedOutfit& Outfit = *Outfits[FMath::RandHelper(Outfits.Num())];
	MatchDye(Tables, *Gender, Gender->Headgear, Outfit.Shirt, 0.6, InOutChoice.Headgear);
	MatchDye(Tables, *Gender, Gender->Shirts, Outfit.Shirt, 0.6, InOutChoice.Shirt);
	MatchDye(Tables, *Gender, Gender->Trousers, Outfit.Trousers, 0.4, InOutChoice.Trousers);
	MatchDye(Tables, *Gender, Gender->Footwear, Outfit.Footwear, 0.4, InOutChoice.Footwear);
}

void AcPreWorldMatchedLook::GiveHair(const AcCore::FCharacterGenerationTables& Tables, AcCore::FCharacterCreation& InOutChoice)
{
	const AcCore::FCreationGender* Gender = Tables.FindGender(InOutChoice.Heritage, InOutChoice.Gender);
	const int32 Styles = Gender ? static_cast<int32>(Gender->HairStyles.size()) : 0;
	if (InOutChoice.HairStyle < 0 || InOutChoice.HairStyle >= Styles || !Gender->HairStyles[InOutChoice.HairStyle].bIsBald)
	{
		return;
	}
	TArray<int32, TInlineAllocator<16>> Hairs;
	for (int32 Style = 0; Style < Styles; ++Style)
	{
		if (!Gender->HairStyles[Style].bIsBald)
		{
			Hairs.Add(Style);
		}
	}
	if (!Hairs.IsEmpty())
	{
		InOutChoice.HairStyle = Hairs[FMath::RandHelper(Hairs.Num())];
	}
}

bool AcPreWorldMatchedLook::IsSame(const AcCore::FCharacterCreation& A, const AcCore::FCharacterCreation& B)
{
	// The creator's screen carries a shade as a float.
	const auto SameShade = [](double X, double Y) { return static_cast<float>(X) == static_cast<float>(Y); };
	const auto Same = [&SameShade](const AcCore::FCreationClothing& X, const AcCore::FCreationClothing& Y)
	{
		return X.Style == Y.Style && X.PaletteTemplateId == Y.PaletteTemplateId && SameShade(X.Shade, Y.Shade);
	};
	return A.Eyes == B.Eyes && A.Nose == B.Nose && A.Mouth == B.Mouth && A.HairColor == B.HairColor &&
		A.EyeColor == B.EyeColor && A.HairStyle == B.HairStyle && SameShade(A.SkinShade, B.SkinShade) &&
		SameShade(A.HairShade, B.HairShade) &&
		Same(A.Headgear, B.Headgear) && Same(A.Shirt, B.Shirt) && Same(A.Trousers, B.Trousers) && Same(A.Footwear, B.Footwear);
}

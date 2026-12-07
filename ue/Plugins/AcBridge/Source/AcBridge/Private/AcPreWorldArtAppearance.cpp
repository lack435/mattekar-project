// The pre-world art manifest's appearance colours (#2156): the reader for its v2 appearance block and the
// lookups the creator's swatches and shade stops paint from.

#include "AcPreWorldArt.h"
#include "AcPreWorldArtUtilities.h"

#include "Dom/JsonObject.h"
#include "ac_bridge_protocol.h"

// D5 member bounds for the appearance block, far above the real corpus (26 bodies, ~50 sets, 30-stop skin
// sets, 9 colours a style). Over a bound, the appearance block is dropped and the rest of the manifest stays.
static constexpr int32 MaxAppearanceSets = 4096;
static constexpr int32 MaxAppearanceStops = 256;
static constexpr int32 MaxAppearanceBodies = 128;
static constexpr int32 MaxAppearanceChoices = 256;

/** The clothing slots' manifest names, in the style kinds' order (12..15). */
static const TCHAR* const AppearanceClothingSlots[4] = {
	TEXT("headgear"), TEXT("shirt"), TEXT("trousers"), TEXT("footwear")};

void FAcPreWorldArtAppearance::Reset()
{
	PaletteSets.Reset();
	Palettes.Reset();
	Bodies.Reset();
}

void FAcPreWorldArtAppearance::SetPaletteSet(uint32 SetId, TArray<FColor> Stops)
{
	PaletteSets.Add(SetId, MoveTemp(Stops));
}

void FAcPreWorldArtAppearance::SetPalette(uint32 PaletteId, const FColor& Color)
{
	Palettes.Add(PaletteId, Color);
}

void FAcPreWorldArtAppearance::AddBody(FAcPreWorldArtAppearanceBody Body)
{
	Bodies.Add(MoveTemp(Body));
}

const FAcPreWorldArtAppearanceBody* FAcPreWorldArtAppearance::FindBody(int32 HeritageKey, int32 GenderKey) const
{
	return Bodies.FindByPredicate([HeritageKey, GenderKey](const FAcPreWorldArtAppearanceBody& Body)
	{
		return Body.HeritageKey == HeritageKey && Body.GenderKey == GenderKey;
	});
}

TArray<TArray<FColor>> FAcPreWorldArtAppearance::FindSets(TConstArrayView<uint32> SetIds) const
{
	TArray<TArray<FColor>> Result;
	for (const uint32 SetId : SetIds)
	{
		const TArray<FColor>* Stops = PaletteSets.Find(SetId);
		if (!Stops || Stops->IsEmpty())
		{
			return {};
		}
		Result.Add(*Stops);
	}
	return Result;
}

TArray<FColor> FAcPreWorldArtAppearance::FindSkinStops(int32 HeritageKey, int32 GenderKey) const
{
	const FAcPreWorldArtAppearanceBody* Body = FindBody(HeritageKey, GenderKey);
	const TArray<FColor>* Stops = Body ? PaletteSets.Find(Body->SkinSet) : nullptr;
	return Stops ? *Stops : TArray<FColor>();
}

TArray<TArray<FColor>> FAcPreWorldArtAppearance::FindHairColors(int32 HeritageKey, int32 GenderKey) const
{
	const FAcPreWorldArtAppearanceBody* Body = FindBody(HeritageKey, GenderKey);
	return Body ? FindSets(Body->HairColorSets) : TArray<TArray<FColor>>();
}

TArray<FColor> FAcPreWorldArtAppearance::FindEyeColors(int32 HeritageKey, int32 GenderKey) const
{
	TArray<FColor> Result;
	if (const FAcPreWorldArtAppearanceBody* Body = FindBody(HeritageKey, GenderKey))
	{
		for (const uint32 PaletteId : Body->EyeColorPalettes)
		{
			const FColor* Color = Palettes.Find(PaletteId);
			if (!Color)
			{
				return {};
			}
			Result.Add(*Color);
		}
	}
	return Result;
}

TArray<TArray<FColor>> FAcPreWorldArtAppearance::FindClothingColors(
	int32 HeritageKey, int32 GenderKey, uint32 StyleKind, int32 Style) const
{
	const int32 Slot = static_cast<int32>(StyleKind) - static_cast<int32>(AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE);
	const FAcPreWorldArtAppearanceBody* Body = FindBody(HeritageKey, GenderKey);
	if (!Body || Slot < 0 || Slot >= 4 || !Body->ClothingStyles[Slot].IsValidIndex(Style))
	{
		return {};
	}
	return FindSets(Body->ClothingStyles[Slot][Style]);
}

/** A "0xTTXXXXXX" data id whose type byte is TypeByte, or false. */
static bool ParseAppearanceDid(const FString& Text, uint32 TypeByte, uint32& OutId)
{
	if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	for (int32 Index = 2; Index < Text.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Text[Index]))
		{
			return false;
		}
	}
	OutId = static_cast<uint32>(FParse::HexNumber64(*Text.Mid(2)));
	return (OutId >> 24) == TypeByte;
}

/** An "RRGGBB" colour, or false. */
static bool ParseAppearanceColor(const FString& Text, FColor& OutColor)
{
	if (Text.Len() != 6)
	{
		return false;
	}
	for (const TCHAR Character : Text)
	{
		if (!FChar::IsHexDigit(Character))
		{
			return false;
		}
	}
	OutColor = FColor::FromHex(Text);
	OutColor.A = 255;
	return true;
}

/** A list of data ids of TypeByte, each naming an entry Known holds, at most MaxAppearanceChoices long. */
template <typename KnownType>
static bool ReadAppearanceIds(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, uint32 TypeByte,
	const KnownType& Known, TArray<uint32>& OutIds)
{
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!Object->TryGetArrayField(Field, Entries) || !Entries || Entries->Num() > MaxAppearanceChoices)
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Entry : *Entries)
	{
		FString Text;
		uint32 Id = 0u;
		if (!Entry.IsValid() || !Entry->TryGetString(Text) || !ParseAppearanceDid(Text, TypeByte, Id) ||
			!Known.Contains(Id))
		{
			return false;
		}
		OutIds.Add(Id);
	}
	return true;
}

/** The palette sets and palettes of the block; false when one is malformed or a list is over its bound. */
static bool ReadAppearanceColors(const TSharedPtr<FJsonObject>& Block, TMap<uint32, TArray<FColor>>& OutSets,
	TMap<uint32, FColor>& OutPalettes)
{
	const TSharedPtr<FJsonObject>* SetObject = nullptr;
	const TSharedPtr<FJsonObject>* PaletteObject = nullptr;
	if (!Block->TryGetObjectField(TEXT("palette_sets"), SetObject) || !SetObject || !SetObject->IsValid() ||
		!Block->TryGetObjectField(TEXT("palettes"), PaletteObject) || !PaletteObject || !PaletteObject->IsValid() ||
		(*SetObject)->Values.Num() > MaxAppearanceSets || (*PaletteObject)->Values.Num() > MaxAppearanceSets)
	{
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*SetObject)->Values)
	{
		uint32 SetId = 0u;
		const TArray<TSharedPtr<FJsonValue>>* Stops = nullptr;
		if (!ParseAppearanceDid(Entry.Key, 0x0Fu, SetId) || !Entry.Value.IsValid() || !Entry.Value->TryGetArray(Stops) ||
			!Stops || Stops->IsEmpty() || Stops->Num() > MaxAppearanceStops)
		{
			return false;
		}
		TArray<FColor>& Colors = OutSets.Add(SetId);
		for (const TSharedPtr<FJsonValue>& Stop : *Stops)
		{
			FString Text;
			FColor Color;
			if (!Stop.IsValid() || !Stop->TryGetString(Text) || !ParseAppearanceColor(Text, Color))
			{
				return false;
			}
			Colors.Add(Color);
		}
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : (*PaletteObject)->Values)
	{
		uint32 PaletteId = 0u;
		FString Text;
		FColor Color;
		if (!ParseAppearanceDid(Entry.Key, 0x04u, PaletteId) || !Entry.Value.IsValid() ||
			!Entry.Value->TryGetString(Text) || !ParseAppearanceColor(Text, Color))
		{
			return false;
		}
		OutPalettes.Add(PaletteId, Color);
	}
	return true;
}

/** One body of the block, every id it names known; false when it is malformed. */
static bool ReadAppearanceBody(const TSharedPtr<FJsonObject>& Object, const TMap<uint32, TArray<FColor>>& Sets,
	const TMap<uint32, FColor>& Palettes, FAcPreWorldArtAppearanceBody& OutBody)
{
	OutBody.HeritageKey = AcPreWorldArtPrivate::IntField(Object, TEXT("heritage_key"), 0);
	OutBody.GenderKey = AcPreWorldArtPrivate::IntField(Object, TEXT("gender_key"), 0);
	if (OutBody.HeritageKey <= 0 || OutBody.GenderKey <= 0 ||
		!ParseAppearanceDid(AcPreWorldArtPrivate::StringField(Object, TEXT("skin")), 0x0Fu, OutBody.SkinSet) ||
		!Sets.Contains(OutBody.SkinSet) ||
		!ReadAppearanceIds(Object, TEXT("hair_colors"), 0x0Fu, Sets, OutBody.HairColorSets) ||
		!ReadAppearanceIds(Object, TEXT("eye_colors"), 0x04u, Palettes, OutBody.EyeColorPalettes))
	{
		return false;
	}
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		const TArray<TSharedPtr<FJsonValue>>* Styles = nullptr;
		if (!Object->TryGetArrayField(AppearanceClothingSlots[Slot], Styles) || !Styles ||
			Styles->Num() > MaxAppearanceChoices)
		{
			return false;
		}
		for (int32 StyleIndex = 0; StyleIndex < Styles->Num(); ++StyleIndex)
		{
			const TSharedPtr<FJsonObject>* Style = nullptr;
			TArray<uint32> Colors;
			// The kind is the slot's own (12..15 in slot order), and a style sits at its native index.
			if (!(*Styles)[StyleIndex].IsValid() || !(*Styles)[StyleIndex]->TryGetObject(Style) || !Style ||
				AcPreWorldArtPrivate::IntField(*Style, TEXT("kind"), 0) !=
					static_cast<int32>(AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE) + Slot ||
				AcPreWorldArtPrivate::IntField(*Style, TEXT("style_index"), -1) != StyleIndex ||
				!ReadAppearanceIds(*Style, TEXT("colors"), 0x0Fu, Sets, Colors) || Colors.IsEmpty())
			{
				return false;
			}
			OutBody.ClothingStyles[Slot].Add(MoveTemp(Colors));
		}
	}
	return true;
}

namespace AcPreWorldArtPrivate
{
	bool ReadAppearance(const TSharedPtr<FJsonObject>& Root, FAcPreWorldArtAppearance& Out)
	{
		Out.Reset();
		const TSharedPtr<FJsonObject>* Block = nullptr;
		if (!Root.IsValid() || !Root->TryGetObjectField(TEXT("appearance"), Block) || !Block || !Block->IsValid())
		{
			return false;
		}
		TMap<uint32, TArray<FColor>> Sets;
		TMap<uint32, FColor> Palettes;
		if (!ReadAppearanceColors(*Block, Sets, Palettes))
		{
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* BodyEntries = nullptr;
		if (!(*Block)->TryGetArrayField(TEXT("bodies"), BodyEntries) || !BodyEntries || BodyEntries->IsEmpty() ||
			BodyEntries->Num() > MaxAppearanceBodies)
		{
			return false;
		}
		TArray<FAcPreWorldArtAppearanceBody> Bodies;
		for (const TSharedPtr<FJsonValue>& Entry : *BodyEntries)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FAcPreWorldArtAppearanceBody Body;
			if (!Entry.IsValid() || !Entry->TryGetObject(Object) || !Object ||
				!ReadAppearanceBody(*Object, Sets, Palettes, Body) ||
				Bodies.ContainsByPredicate([&Body](const FAcPreWorldArtAppearanceBody& Existing)
				{
					return Existing.HeritageKey == Body.HeritageKey && Existing.GenderKey == Body.GenderKey;
				}))
			{
				return false;
			}
			Bodies.Add(MoveTemp(Body));
		}
		for (TPair<uint32, TArray<FColor>>& Set : Sets)
		{
			Out.SetPaletteSet(Set.Key, MoveTemp(Set.Value));
		}
		for (const TPair<uint32, FColor>& Palette : Palettes)
		{
			Out.SetPalette(Palette.Key, Palette.Value);
		}
		for (FAcPreWorldArtAppearanceBody& Body : Bodies)
		{
			Out.AddBody(MoveTemp(Body));
		}
		return true;
	}
}

// The appearance editor's rows and swatches (#2903), gathered from the catalog, a proposal and the art's colours.
// Moved out of the pre-world screen (AcPreWorldScreenCreation.cpp, AcPreWorldScreenAppearance.cpp) so an in-world
// host gathers exactly what the creator does; behavior is unchanged.

#include "AcAppearanceEditorRows.h"

#include "AcPreWorldArt.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldCreationStep.h"
#include "Internationalization/Text.h"

/** A clothing colour or shade field's slot: its style kind, the style, its colour and its shade in Proposal. */
static bool AppearanceEditorClothingSlot(const AcPreWorldCreationProposal& Proposal, EAcPreWorldCreationField Field,
	uint32& OutStyleKind, int32& OutStyle, int32& OutColor, float& OutShade)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::HeadgearColor:
	case EAcPreWorldCreationField::HeadgearShade:
		OutStyleKind = AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE;
		OutStyle = Proposal.headgear_style_index;
		OutColor = Proposal.headgear_color_index;
		OutShade = Proposal.headgear_shade;
		return true;
	case EAcPreWorldCreationField::ShirtColor:
	case EAcPreWorldCreationField::ShirtShade:
		OutStyleKind = AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE;
		OutStyle = Proposal.shirt_style_index;
		OutColor = Proposal.shirt_color_index;
		OutShade = Proposal.shirt_shade;
		return true;
	case EAcPreWorldCreationField::TrousersColor:
	case EAcPreWorldCreationField::TrousersShade:
		OutStyleKind = AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE;
		OutStyle = Proposal.trousers_style_index;
		OutColor = Proposal.trousers_color_index;
		OutShade = Proposal.trousers_shade;
		return true;
	case EAcPreWorldCreationField::FootwearColor:
	case EAcPreWorldCreationField::FootwearShade:
		OutStyleKind = AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE;
		OutStyle = Proposal.footwear_style_index;
		OutColor = Proposal.footwear_color_index;
		OutShade = Proposal.footwear_shade;
		return true;
	default:
		return false;
	}
}

FString AcAppearanceEditorRows::FindOptionLabel(const FAcPreWorldCreationCatalogState& Catalog, uint32 Kind,
	int32 NativeIndex, uint32 HeritageKey, uint32 GenderKey)
{
	for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
	{
		if (Option.Kind == Kind && static_cast<int32>(Option.NativeIndex) == NativeIndex &&
			Option.HeritageKey == HeritageKey && Option.GenderKey == GenderKey &&
			(Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) == 0u)
		{
			return !Option.Label.IsEmpty() ? Option.Label : FString::Printf(TEXT("Option %d"), NativeIndex);
		}
	}
	return NativeIndex == -1 ? FString(TEXT("None")) : FString::Printf(TEXT("Option %d"), NativeIndex);
}

TArray<FAcPreWorldCreationChoiceRow> AcAppearanceEditorRows::GatherRows(const FAcPreWorldCreationCatalogState& Catalog,
	const AcPreWorldCreationProposal& Proposal, const FAcPreWorldArtAppearance* Appearance,
	TConstArrayView<EAcPreWorldCreationField> Fields)
{
	TArray<FAcPreWorldCreationChoiceRow> Rows;
	const AcPreWorldCreationProposal& Echo = Proposal;
	auto AddRow = [&Rows](const FString& Label, const FString& Value, EAcPreWorldCreationField Field)
	{
		Rows.Add(FAcPreWorldCreationChoiceRow{Label, Value, Field, 0});
	};
	// Each colour row directly before its shade row (review 19: "the hair color and hair shade need to be
	// right after each other"): the face, the skin's shade, then hair and each clothing slot as style,
	// colour, shade. A shade row has no catalog kind (Kind 0) and reads its shade (Shade).
	struct FAppearanceRow
	{
		const TCHAR* Label;
		uint32 Kind;
		int32 Current;
		float Shade;
		EAcPreWorldCreationField Field;
	};
	const FAppearanceRow AppearanceRows[] = {
		{TEXT("Eyes"), AC_PREWORLD_CREATION_OPTION_EYES, Echo.eyes_index, 0.0f, EAcPreWorldCreationField::Eyes},
		{TEXT("Eye color"), AC_PREWORLD_CREATION_OPTION_EYE_COLOR, Echo.eye_color_index, 0.0f,
			EAcPreWorldCreationField::EyeColor},
		{TEXT("Nose"), AC_PREWORLD_CREATION_OPTION_NOSE, Echo.nose_index, 0.0f, EAcPreWorldCreationField::Nose},
		{TEXT("Mouth"), AC_PREWORLD_CREATION_OPTION_MOUTH, Echo.mouth_index, 0.0f, EAcPreWorldCreationField::Mouth},
		{TEXT("Skin shade"), 0u, 0, Echo.skin_shade, EAcPreWorldCreationField::SkinShade},
		{TEXT("Hair style"), AC_PREWORLD_CREATION_OPTION_HAIR_STYLE, Echo.hair_style_index, 0.0f,
			EAcPreWorldCreationField::HairStyle},
		{TEXT("Hair color"), AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, Echo.hair_color_index, 0.0f,
			EAcPreWorldCreationField::HairColor},
		{TEXT("Hair shade"), 0u, 0, Echo.hair_shade, EAcPreWorldCreationField::HairShade},
		{TEXT("Headgear"), AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE, Echo.headgear_style_index, 0.0f,
			EAcPreWorldCreationField::HeadgearStyle},
		{TEXT("Headgear color"), AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Echo.headgear_color_index, 0.0f,
			EAcPreWorldCreationField::HeadgearColor},
		{TEXT("Headgear shade"), 0u, 0, Echo.headgear_shade, EAcPreWorldCreationField::HeadgearShade},
		{TEXT("Shirt style"), AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE, Echo.shirt_style_index, 0.0f,
			EAcPreWorldCreationField::ShirtStyle},
		{TEXT("Shirt color"), AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Echo.shirt_color_index, 0.0f,
			EAcPreWorldCreationField::ShirtColor},
		{TEXT("Shirt shade"), 0u, 0, Echo.shirt_shade, EAcPreWorldCreationField::ShirtShade},
		{TEXT("Trousers style"), AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE, Echo.trousers_style_index, 0.0f,
			EAcPreWorldCreationField::TrousersStyle},
		{TEXT("Trousers color"), AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Echo.trousers_color_index, 0.0f,
			EAcPreWorldCreationField::TrousersColor},
		{TEXT("Trousers shade"), 0u, 0, Echo.trousers_shade, EAcPreWorldCreationField::TrousersShade},
		{TEXT("Footwear style"), AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE, Echo.footwear_style_index, 0.0f,
			EAcPreWorldCreationField::FootwearStyle},
		{TEXT("Footwear color"), AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Echo.footwear_color_index, 0.0f,
			EAcPreWorldCreationField::FootwearColor},
		{TEXT("Footwear shade"), 0u, 0, Echo.footwear_shade, EAcPreWorldCreationField::FootwearShade},
	};
	// Retail's appearance page has no nose, mouth or clothing for the Gear Knight and the Olthoi.
	const bool bFaceAndClothing = AcPreWorldCreationAppearance::HasFaceAndClothing(Echo.heritage_key);
	for (const FAppearanceRow& Row : AppearanceRows)
	{
		if (!Fields.Contains(Row.Field))
		{
			continue;
		}
		if (!bFaceAndClothing && Row.Field != EAcPreWorldCreationField::Eyes &&
			Row.Field != EAcPreWorldCreationField::EyeColor && Row.Field != EAcPreWorldCreationField::SkinShade &&
			Row.Field != EAcPreWorldCreationField::HairStyle && Row.Field != EAcPreWorldCreationField::HairColor &&
			Row.Field != EAcPreWorldCreationField::HairShade)
		{
			continue;
		}
		if (Echo.headgear_style_index == -1 &&
			(Row.Field == EAcPreWorldCreationField::HeadgearColor || Row.Field == EAcPreWorldCreationField::HeadgearShade))
		{
			// The optional slot can retain a color, but neither dependent choice applies without headgear.
			AddRow(Row.Label, TEXT("None"), Row.Field);
			continue;
		}
		if (AcPreWorldCreationStep::IsShade(Row.Field))
		{
			// With the shade's stops known, the stop it picks ("Shade 6 of 13");
			// else the raw shade.
			FAcPreWorldAppearancePicker Picker;
			const FString Value = GatherPicker(Catalog, Echo, Appearance, Row.Field, Picker) && Picker.bShadeStops
				? FText::Format(NSLOCTEXT("MattekarPreWorld", "CreationShadePosition", "Shade {0} of {1}"),
					FText::AsNumber(Picker.Selected + 1), FText::AsNumber(Picker.Colors.Num())).ToString()
				: FString::Printf(TEXT("%.2f"), Row.Shade);
			AddRow(Row.Label, Value, Row.Field);
			continue;
		}
		// A named choice (a clothing style) shows its name; an unnamed one its place, as retail's spinners
		// do ("3 of 9"), never an internal index.
		FString Value = FindOptionLabel(Catalog, Row.Kind, Row.Current, Echo.heritage_key, Echo.gender_key);
		const bool bNamed = Catalog.Options.ContainsByPredicate(
			[&Row, &Echo](const FAcPreWorldCreationOptionState& Option)
			{
				return Option.Kind == Row.Kind && static_cast<int32>(Option.NativeIndex) == Row.Current &&
					Option.HeritageKey == Echo.heritage_key && Option.GenderKey == Echo.gender_key &&
					!Option.Label.IsEmpty();
			});
		const TArray<int32> Values = AcPreWorldCreationStep::ChoiceValues(Catalog, Echo, Row.Field);
		const int32 Position = Values.IndexOfByKey(Row.Current);
		if (!bNamed && Row.Current != -1 && Position != INDEX_NONE)
		{
			Value = FText::Format(NSLOCTEXT("MattekarPreWorld", "CreationChoicePosition", "{0} of {1}"),
				FText::AsNumber(Position + 1), FText::AsNumber(Values.Num())).ToString();
		}
		AddRow(Row.Label, Value, Row.Field);
	}
	return Rows;
}

bool AcAppearanceEditorRows::GatherPicker(const FAcPreWorldCreationCatalogState& Catalog,
	const AcPreWorldCreationProposal& Proposal, const FAcPreWorldArtAppearance* Appearance,
	EAcPreWorldCreationField Field, FAcPreWorldAppearancePicker& OutPicker)
{
	OutPicker = FAcPreWorldAppearancePicker();
	if (!Appearance || Appearance->IsEmpty())
	{
		return false;
	}
	const AcPreWorldCreationProposal& Echo = Proposal;
	const int32 Heritage = static_cast<int32>(Echo.heritage_key);
	const int32 Gender = static_cast<int32>(Echo.gender_key);
	// A choice's swatches: each colour the catalog offers, at the shade its field has now. The art must list
	// exactly the catalog's options (native indexes 0..N-1), or the row keeps its text alone.
	const auto Choices = [&](const TArray<TArray<FColor>>& Sets, float Shade, int32 Current)
	{
		const TArray<int32> Values = AcPreWorldCreationStep::ChoiceValues(Catalog, Echo, Field);
		if (Values.IsEmpty() || Values.Num() != Sets.Num())
		{
			return false;
		}
		for (const int32 Value : Values)
		{
			if (!Sets.IsValidIndex(Value))
			{
				return false;
			}
			const TArray<FColor>& Stops = Sets[Value];
			OutPicker.Colors.Add(Stops[AcPreWorldCreationAppearance::ShadeStop(Shade, Stops.Num())]);
		}
		OutPicker.Values = Values;
		OutPicker.Selected = Values.IndexOfByKey(Current);
		return true;
	};
	// A shade's stops: the palettes its set offers, in the client's order.
	const auto Stops = [&](const TArray<FColor>& Colors, float Shade)
	{
		if (Colors.IsEmpty())
		{
			return false;
		}
		OutPicker.bShadeStops = true;
		OutPicker.Colors = Colors;
		for (int32 Stop = 0; Stop < Colors.Num(); ++Stop)
		{
			OutPicker.Values.Add(Stop);
		}
		OutPicker.Selected = AcPreWorldCreationAppearance::ShadeStop(Shade, Colors.Num());
		return true;
	};
	uint32 StyleKind = 0u;
	int32 Style = -1;
	int32 Color = -1;
	float Shade = 0.0f;
	bool bGathered = false;
	switch (Field)
	{
	case EAcPreWorldCreationField::HairColor:
		bGathered = Choices(Appearance->FindHairColors(Heritage, Gender), Echo.hair_shade, Echo.hair_color_index);
		break;
	case EAcPreWorldCreationField::EyeColor:
	{
		// An eye colour has no shade: each is one colour.
		TArray<TArray<FColor>> Sets;
		for (const FColor& Eye : Appearance->FindEyeColors(Heritage, Gender))
		{
			Sets.Add({Eye});
		}
		bGathered = Choices(Sets, 0.0f, Echo.eye_color_index);
		break;
	}
	case EAcPreWorldCreationField::SkinShade:
		bGathered = Stops(Appearance->FindSkinStops(Heritage, Gender), Echo.skin_shade);
		break;
	case EAcPreWorldCreationField::HairShade:
	{
		const TArray<TArray<FColor>> Sets = Appearance->FindHairColors(Heritage, Gender);
		bGathered = Sets.IsValidIndex(Echo.hair_color_index) && Stops(Sets[Echo.hair_color_index], Echo.hair_shade);
		break;
	}
	default:
		if (AppearanceEditorClothingSlot(Echo, Field, StyleKind, Style, Color, Shade) && Style >= 0)
		{
			const TArray<TArray<FColor>> Sets = Appearance->FindClothingColors(Heritage, Gender, StyleKind, Style);
			bGathered = AcPreWorldCreationStep::IsShade(Field)
				? Sets.IsValidIndex(Color) && Stops(Sets[Color], Shade)
				: Choices(Sets, Shade, Color);
		}
		break;
	}
	if (!bGathered)
	{
		OutPicker = FAcPreWorldAppearancePicker();
	}
	return bGathered;
}

TPair<bool, bool> AcAppearanceEditorRows::ClampToShadeStops(TPair<bool, bool> Arrows,
	const FAcPreWorldAppearancePicker* Picker)
{
	if (Picker && Picker->bShadeStops)
	{
		// With its stops known, a shade's arrows step by stop, off at either end.
		Arrows.Key = Arrows.Key && Picker->Selected > 0;
		Arrows.Value = Arrows.Value && Picker->Selected < Picker->Colors.Num() - 1;
	}
	return Arrows;
}

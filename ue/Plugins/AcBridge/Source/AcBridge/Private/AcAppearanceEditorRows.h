#pragma once

#include "AcAppearanceEditor.h"
#include "AcBridgeReaderTypes.h"
#include "AcPreWorldCreationField.h"
#include "Containers/ArrayView.h"
#include "Templates/Tuple.h"

class FAcPreWorldArtAppearance;

/**
 * What the appearance editor (UAcAppearanceEditor) shows, gathered from the catalog, a proposal and the art's
 * appearance colours alone: pure, so the pre-world creator and an in-world host (the barber, #2903) gather the
 * same rows and swatches.
 */
namespace AcAppearanceEditorRows
{
	/** Every appearance field the creator's Appearance page shows: the face, the skin, the hair and the clothing. */
	inline constexpr EAcPreWorldCreationField AllFields[] = {
		EAcPreWorldCreationField::Eyes, EAcPreWorldCreationField::EyeColor, EAcPreWorldCreationField::Nose,
		EAcPreWorldCreationField::Mouth, EAcPreWorldCreationField::SkinShade, EAcPreWorldCreationField::HairStyle,
		EAcPreWorldCreationField::HairColor, EAcPreWorldCreationField::HairShade,
		EAcPreWorldCreationField::HeadgearStyle, EAcPreWorldCreationField::HeadgearColor,
		EAcPreWorldCreationField::HeadgearShade, EAcPreWorldCreationField::ShirtStyle,
		EAcPreWorldCreationField::ShirtColor, EAcPreWorldCreationField::ShirtShade,
		EAcPreWorldCreationField::TrousersStyle, EAcPreWorldCreationField::TrousersColor,
		EAcPreWorldCreationField::TrousersShade, EAcPreWorldCreationField::FootwearStyle,
		EAcPreWorldCreationField::FootwearColor, EAcPreWorldCreationField::FootwearShade};

	/** The face and hair alone, never the clothing: what a barber changes (#2903). */
	inline constexpr EAcPreWorldCreationField FaceAndHairFields[] = {
		EAcPreWorldCreationField::Eyes, EAcPreWorldCreationField::EyeColor, EAcPreWorldCreationField::Nose,
		EAcPreWorldCreationField::Mouth, EAcPreWorldCreationField::SkinShade, EAcPreWorldCreationField::HairStyle,
		EAcPreWorldCreationField::HairColor, EAcPreWorldCreationField::HairShade};

	/** A choice row's pool key: its field, and the attribute or skill it steps. */
	inline int32 RowKey(EAcPreWorldCreationField Field, int32 Index)
	{
		return (static_cast<int32>(Field) << 16) | (Index & 0xFFFF);
	}

	/**
	 * The catalog's label for an option in its scope (a heritage default entry never counts); "Option <n>" when it
	 * has none, and "None" for -1 (no headgear).
	 */
	FString FindOptionLabel(const FAcPreWorldCreationCatalogState& Catalog, uint32 Kind, int32 NativeIndex,
		uint32 HeritageKey, uint32 GenderKey);

	/**
	 * The rows for Fields (in the editor's own order, not Fields'), as Proposal reads them: each colour row directly
	 * before its shade row (review 19), a named choice by its name, an unnamed one by its place ("3 of 9"), a shade by
	 * its stop when the art has its stops ("Shade 6 of 13"). Retail's Gear Knight and Olthoi have no nose, mouth or
	 * clothing rows. The rows' arrows are left off for the host to set.
	 */
	TArray<FAcPreWorldCreationChoiceRow> GatherRows(const FAcPreWorldCreationCatalogState& Catalog,
		const AcPreWorldCreationProposal& Proposal, const FAcPreWorldArtAppearance* Appearance,
		TConstArrayView<EAcPreWorldCreationField> Fields);

	/**
	 * Field's swatches for Proposal (#2156): a choice's colours at its current shade, or a shade's stops. False (and
	 * OutPicker empty) without the art's colours, for a field with none, or when the art's colours do not match the
	 * catalog's options.
	 */
	bool GatherPicker(const FAcPreWorldCreationCatalogState& Catalog, const AcPreWorldCreationProposal& Proposal,
		const FAcPreWorldArtAppearance* Appearance, EAcPreWorldCreationField Field,
		FAcPreWorldAppearancePicker& OutPicker);

	/** Arrows (decrease, increase) as a shade with known stops has them: off at its first and last stop. */
	TPair<bool, bool> ClampToShadeStops(TPair<bool, bool> Arrows, const FAcPreWorldAppearancePicker* Picker);
}

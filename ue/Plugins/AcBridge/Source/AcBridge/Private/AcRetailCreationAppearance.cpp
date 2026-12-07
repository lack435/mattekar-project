#include "AcRetailCreationScreen.h"

#include "AcOriginalViewUiAppearance.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldDomain.h"

void UAcRetailCreationScreen::PresentAppearance()
{
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	Window->SetState(0x100003A7, Draft.gender_key == 2 ? 0x10000017 : 0x10000016);
	Window->SetState(0x100003A8, Draft.gender_key == 1 ? 0x10000017 : 0x10000016);
	Window->SetState(0x100003A9, !bClothes ? 0x10000017 : 0x10000016);
	Window->SetState(0x100003AA, bClothes ? 0x10000017 : 0x10000016);
	Window->SetVisible(0x100003AE, !bClothes);
	Window->SetVisible(0x100003B4, bClothes);
	static constexpr EAcPreWorldCreationField Face[] = {EAcPreWorldCreationField::HairStyle,
		EAcPreWorldCreationField::Eyes, EAcPreWorldCreationField::Nose, EAcPreWorldCreationField::Mouth,
		EAcPreWorldCreationField::SkinShade};
	static constexpr EAcPreWorldCreationField Clothes[] = {EAcPreWorldCreationField::HeadgearStyle,
		EAcPreWorldCreationField::ShirtStyle, EAcPreWorldCreationField::TrousersStyle, EAcPreWorldCreationField::FootwearStyle};
	for (int32 Index = 0; Index < (bClothes ? 4 : 5); ++Index)
	{
		const uint32 Row = (bClothes ? 0x100003B5u : 0x100003AFu) + Index;
		const EAcPreWorldCreationField Field = bClothes ? Clothes[Index] : Face[Index];
		Window->SetHighlighted(Row, Field == AppearanceField);
		Window->SetChildGhosted(Row, 0x1000030A, !CanEdit() || !Domain->CanStepCreation(Field, 0, -1));
		Window->SetChildGhosted(Row, 0x1000030B, !CanEdit() || !Domain->CanStepCreation(Field, 0, 1));
	}
	Swatches.Reset();
	bHasColor = false;
	bHasShade = false;
	int32 Selected = 0;
	float Shade = 0.0f;
	TArray<uint32> Hair, Eyes;
	uint32 Skin = 0, Environment = 0;
	IAcOriginalViewUiAppearance::GetRetail()->FindBarberArt(Draft.heritage_key, Draft.gender_key, Hair, Eyes, Skin, Environment);
	if (AppearanceField == EAcPreWorldCreationField::HairStyle)
	{
		Swatches = MoveTemp(Hair);
		ColorField = EAcPreWorldCreationField::HairColor;
		ShadeField = EAcPreWorldCreationField::HairShade;
		Selected = Draft.hair_color_index;
		Shade = Draft.hair_shade;
		bHasColor = bHasShade = !Swatches.IsEmpty();
	}
	else if (AppearanceField == EAcPreWorldCreationField::Eyes)
	{
		Swatches = MoveTemp(Eyes);
		ColorField = EAcPreWorldCreationField::EyeColor;
		Selected = Draft.eye_color_index;
		bHasColor = !Swatches.IsEmpty();
	}
	else if (AppearanceField == EAcPreWorldCreationField::SkinShade && Skin)
	{
		Swatches.Add(Skin);
		ShadeField = EAcPreWorldCreationField::SkinShade;
		Shade = Draft.skin_shade;
		bHasShade = true;
	}
	else if (bClothes && Art)
	{
		const int32 ClothingSlot = AppearanceField == EAcPreWorldCreationField::HeadgearStyle ? 0 :
			AppearanceField == EAcPreWorldCreationField::ShirtStyle ? 1 :
			AppearanceField == EAcPreWorldCreationField::TrousersStyle ? 2 : 3;
		const int32 Styles[] = {Draft.headgear_style_index, Draft.shirt_style_index, Draft.trousers_style_index, Draft.footwear_style_index};
		const int32 Colors[] = {Draft.headgear_color_index, Draft.shirt_color_index, Draft.trousers_color_index, Draft.footwear_color_index};
		const float Shades[] = {Draft.headgear_shade, Draft.shirt_shade, Draft.trousers_shade, Draft.footwear_shade};
		static constexpr EAcPreWorldCreationField ColorFields[] = {EAcPreWorldCreationField::HeadgearColor,
			EAcPreWorldCreationField::ShirtColor, EAcPreWorldCreationField::TrousersColor, EAcPreWorldCreationField::FootwearColor};
		static constexpr EAcPreWorldCreationField ShadeFields[] = {EAcPreWorldCreationField::HeadgearShade,
			EAcPreWorldCreationField::ShirtShade, EAcPreWorldCreationField::TrousersShade, EAcPreWorldCreationField::FootwearShade};
		const TArray<TArray<FColor>> ColorsByShade = Art->GetAppearance().FindClothingColors(Draft.heritage_key,
			Draft.gender_key, AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE + ClothingSlot, Styles[ClothingSlot]);
		for (const TArray<FColor>& Stops : ColorsByShade)
		{
			if (!Stops.IsEmpty()) { Swatches.Add(Stops[Stops.Num() / 2].ToPackedARGB()); }
		}
		ColorField = ColorFields[ClothingSlot];
		ShadeField = ShadeFields[ClothingSlot];
		Selected = Colors[ClothingSlot];
		Shade = Shades[ClothingSlot];
		bHasColor = bHasShade = !Swatches.IsEmpty();
	}
	for (int32 Index = 0; Index < 9; ++Index)
	{
		const bool bTint = Swatches.IsValidIndex(Index);
		Window->SetVisible(0x10000318u + Index, bTint && Selected == Index);
		Window->SetImage(0x1000030Fu + Index, bTint ? 0x06004D46 : 0x06005DA5,
			bTint ? EAcRetailImageColor::ReplaceOpaqueBlack : EAcRetailImageColor::Original, bTint ? Swatches[Index] : 0u);
		Window->SetGhosted(0x1000030Fu + Index, !CanEdit() || !bHasColor || !bTint);
	}
	const bool bDisk = bHasShade && Swatches.IsValidIndex(Selected);
	Window->SetImage(0x1000030E, bDisk ? 0x06004D45 : 0x06005DA6,
		bDisk ? EAcRetailImageColor::Multiply : EAcRetailImageColor::Original, bDisk ? Swatches[Selected] : 0u);
	Window->SetVisible(0x10000321, bHasShade);
	Window->SetSliderPosition(0x10000321, Shade);
}

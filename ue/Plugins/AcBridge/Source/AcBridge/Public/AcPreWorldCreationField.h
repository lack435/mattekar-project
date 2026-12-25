#pragma once

#include "CoreMinimal.h"

/** A character-creation field a pre-world choice stepper steps (AcPreWorldCreationStep). */
enum class EAcPreWorldCreationField : uint8
{
	Heritage,
	Gender,
	Template,
	StartArea,
	Eyes,
	Nose,
	Mouth,
	HairColor,
	EyeColor,
	HairStyle,
	HeadgearStyle,
	HeadgearColor,
	ShirtStyle,
	ShirtColor,
	TrousersStyle,
	TrousersColor,
	FootwearStyle,
	FootwearColor,
	SkinShade,
	HairShade,
	HeadgearShade,
	ShirtShade,
	TrousersShade,
	FootwearShade,
	Attribute,
	Skill,
};

/** What the creator's Random changes: one page's choices (the hosted creator), or the whole character. */
enum class EAcPreWorldCreationRandomScope : uint8
{
	Character,
	Heritage,
	Profession,
	Skills,
	Face,
	Clothing,
	Town,
	/** The face and the clothing, for a page that holds both. */
	Appearance,
};

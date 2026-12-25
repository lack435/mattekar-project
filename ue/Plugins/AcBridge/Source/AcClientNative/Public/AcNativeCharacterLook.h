#pragma once

#include "AcCore/AcCreateObject.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcNativeObjectAppearance.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace AcCore
{
	class FShadowState;
}

/**
 * One object's look as the server describes it (its CreateObject and later description updates): ids and ranges only,
 * which the player's own DATs turn into meshes, textures and colours (FAcNativeSession::ComposeCharacterLook).
 */
struct FAcNativeObjectLook
{
	uint32 SetupId = 0;
	/** A Remastered item can be drawn per weenie (AcItemReplacement::FindWeeniePayload). */
	uint32 WeenieClassId = 0;
	float Scale = 1.0f;
	/** The base palette, and the ranges other palettes replace in it. */
	uint32 PaletteId = 0;
	TArray<AcCore::FSubpalette> Subpalettes;
	TArray<AcCore::FTextureMapChange> TextureChanges;
	TArray<AcCore::FAnimationPartChange> PartChanges;

	ACCLIENTNATIVE_API bool operator==(const FAcNativeObjectLook& Other) const;
};

/** An item drawn on the character: a weapon, shield or caster. Worn armour is part of the body's look instead. */
struct FAcNativeHeldLook
{
	FAcNativeObjectLook Object;
	/** The body setup's holding location it hangs from (its parent location), and its own placement frame. */
	uint32 LocationId = 0;
	uint32 PlacementId = 0;

	ACCLIENTNATIVE_API bool operator==(const FAcNativeHeldLook& Other) const;
};

/** What the character in world looks like now, and the few facts that describe them (#9476). */
struct FAcNativeCharacterLook
{
	uint32 CharacterId = 0;
	int32 Level = 0;
	/** ACE's HeritageGroup (1-13) and Gender (1 male, 2 female); 0 when the server gave none. */
	int32 Heritage = 0;
	int32 Gender = 0;
	FAcNativeObjectLook Body;
	TArray<FAcNativeHeldLook> Held;

	ACCLIENTNATIVE_API bool operator==(const FAcNativeCharacterLook& Other) const;
};

/** World's own player's look; false until its body and properties have arrived. */
ACCLIENTNATIVE_API bool AcReadCharacterLook(const AcCore::FShadowState& World, FAcNativeCharacterLook& Out);

/** A held item ready to draw: its model and dress, and where it sits on the body. */
struct FAcNativeHeldAppearance
{
	FAcNativeObjectAppearance Appearance;
	float Scale = 1.0f;
	uint32 LocationId = 0;
	uint32 PlacementId = 0;
	/** The body's part it rides (its setup's part index) and its frame there, in AC's axes and metres. */
	uint32 ParentPart = 0;
	AcCore::FDatFrame PartRelative{};
};

/** A look composed through the player's DATs: what a character preview stage dresses its figure in. */
struct FAcNativeCharacterAppearance
{
	FAcNativeObjectAppearance Body;
	float Scale = 1.0f;
	TArray<FAcNativeHeldAppearance> Held;
};

/**
 * FAcNativeSession::ComposeCharacterLook without a session: Look through the DATs in DatDirectory, false when they lack
 * its body. It opens and reads the DATs, so call it on a worker.
 */
ACCLIENTNATIVE_API bool AcComposeCharacterLook(
	const FAcNativeCharacterLook& Look, const FString& DatDirectory, FAcNativeCharacterAppearance& Out);

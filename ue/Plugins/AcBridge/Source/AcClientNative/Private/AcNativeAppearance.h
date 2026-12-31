#pragma once

#include "AcCore/AcCreateObject.h"
#include "AcCore/AcDatContainer.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"

#include <map>
#include <unordered_map>

namespace AcCore
{
	class FShadowState;
	struct FShadowObject;
}
struct AcBridgeFrame;
struct FAcNativeObjectAppearance;
struct FAcNativePaletteStamps;
struct FAcNativeCharacterLook;
struct FAcNativeCharacterAppearance;

/** Cached DAT colors and part identities used to complete a native world frame. */
class FAcNativeAppearance final
{
public:
	/**
	 * Reads the DAT records Apply will need for Object, so the game thread finds them cached (#8623). Call it before the
	 * object enters the world state, on the thread that receives it, without Mutex: Mutex guards every other call on
	 * this object and is held here only to look at and fill the caches, never across a read.
	 */
	void Prepare(const AcCore::FCreateObject& Object, const FString& DatDirectory, FCriticalSection& Mutex);
	/** With Stamps, which describe Frame's palette slots, a slot that already holds its palette is not written again. */
	void Apply(const AcCore::FShadowState& World, const FString& DatDirectory, AcBridgeFrame& Frame,
		FAcNativePaletteStamps* Stamps = nullptr);
	/**
	 * #8701: Object's model and dress as Apply would publish it for a world row (its part swaps, texture overrides and
	 * composed palette), for an object the frame need not carry (an item in a pack). False with no model.
	 */
	bool ComposeObject(const AcCore::FCreateObject& Object, const FString& DatDirectory, FAcNativeObjectAppearance& Out);
	/** #9476: a recorded character's body and held items through ComposeObject; false when the DATs lack the body. */
	bool ComposeCharacterLook(const FAcNativeCharacterLook& Look, const FString& DatDirectory,
		FAcNativeCharacterAppearance& Out);
	/**
	 * Filter wire TextureChanges to the surfaces each applied part actually draws, matching the
	 * retail bridge's composed-vs-default surface diff (bridge/src/object_walk.cpp) and datpipe's
	 * ItemPalettes.TextureChanges. Falls back to the raw changes when the DAT or part is unreadable.
	 */
	std::vector<AcCore::FTextureMapChange> AppliedTextureChanges(const AcCore::FCreateObject& Object, const FString& DatDirectory);
	/** The same for an object of the world state, kept until its look changes. */
	const std::vector<AcCore::FTextureMapChange>& AppliedTextureChanges(const AcCore::FShadowObject& Object, const FString& DatDirectory);

private:
	struct FCachedPartTextures
	{
		bool bValid = false;
		std::vector<uint32> Textures;
	};
	struct FCachedPalette
	{
		uint32 Base = 0;
		std::vector<AcCore::FSubpalette> Ranges;
		std::vector<uint32> Colors;
		/** This composition's number in FAcNativePaletteStamps. */
		uint64 Stamp = 0;
		uint64 Seen = 0;
	};
	/** What Apply reads out of one object's setup and appearance, kept for its FShadowObject::LookRevision. */
	struct FLook
	{
		uint64 Revision = 0;
		uint64 Seen = 0;
		/** The setup's parts, the object's own in their place. */
		std::vector<uint32> Parts;
		/** Changes that alter a part, as published: index and model. */
		std::vector<AcCore::FAnimationPartChange> Swaps;
		/** Indices of the parts that draw the object's base palette. */
		std::vector<uint32> PaletteParts;
		std::vector<AcCore::FTextureMapChange> Textures;
		bool bHasTextures = false;
		bool bHasPortal = false;
	};
	FLook& FindLook(const AcCore::FShadowObject& Object, bool bHasPortal);
	bool EnsurePortal(const FString& Directory);
	std::vector<uint32> FindDefaultParts(uint32 Model);
	uint32 FindPartPalette(uint32 GfxObj);
	const FCachedPartTextures& FindPartTextures(uint32 GfxObj);
	void AppendPalette(const AcCore::FCreateObject& Object, const FLook& Look, AcBridgeFrame& Frame,
		FAcNativePaletteStamps* Stamps);
	void AppendPlayerSources(const AcCore::FShadowState& World, const std::vector<uint32>& Parts, AcBridgeFrame& Frame) const;

	TSharedPtr<const AcCore::FDatContainer> Portal; // Null until opened, and when it cannot be.
	bool bTriedOpen = false;
	uint64 Generation = 0;
	std::map<uint32, std::vector<uint32>> Setups;
	std::map<uint32, uint32> PartPalettes;
	std::map<uint32, FCachedPartTextures> PartTextures;
	std::map<uint32, FCachedPalette> Palettes;
	std::unordered_map<uint32, FLook> Looks;
	/** Palettes Prepare composed for objects no frame has shown yet; AppendPalette takes them. */
	std::map<uint32, FCachedPalette> PreparedPalettes;
	/** ComposeObject's last composed palette (a preview asks for the same object frame after frame). */
	FCachedPalette ComposedPalette;
};

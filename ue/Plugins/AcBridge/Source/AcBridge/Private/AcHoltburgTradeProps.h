#pragma once

#include "CoreMinimal.h"

class UStaticMeshComponent;

namespace AcHoltburgTradeProps
{
struct FProp
{
	uint32 Model;
	const TCHAR* Name;
	/** Drawn for every placement in the world, not only Holtburg's: the hay is the commonest dungeon floor prop
	 *  (4,700 straw piles in 239 dungeons), and the reviewer judged the barn's remaster right for them. */
	bool bGlobal = false;
};

inline constexpr FProp Props[] = {
	{0x01000075, TEXT("hide_roll")},
	{0x01000C00, TEXT("sleeping_mat")},
	{0x02000FB4, TEXT("backpack")},
	{0x0100069A, TEXT("hay"), true},
	{0x01000E0E, TEXT("hanging_chain")},
	{0x020000F8, TEXT("necklace"), true},
	{0x02000179, TEXT("sapphire")},
	{0x020001C0, TEXT("short_rail")},
	{0x0200022D, TEXT("long_rail")},
};

/** Whether a model takes its trade prop everywhere, so any cell placing it loads the set. */
inline bool IsGlobal(uint32 ModelId)
{
	for (const FProp& Prop : Props)
	{
		if (Prop.Model == ModelId) { return Prop.bGlobal; }
	}
	return false;
}

inline FString AssetPath(const TCHAR* Name)
{
	return FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_")) + Name;
}

// Stationary town placements only: inventory/equipped items retain their presentation. A prop
// is replaced in Holtburg, anywhere it furnishes a cell of a shared building room
// (AcHoltburgInteriors::IsSharedRoom), whose every copy carries Holtburg's interior (#3104), and
// everywhere when it is global (FProp::bGlobal).
void Attach(UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock, bool bInSharedRoom = false);
}

#pragma once

#include "CoreMinimal.h"

class UStaticMeshComponent;

namespace AcHoltburgTradeProps
{
struct FProp
{
	uint32 Model;
	const TCHAR* Name;
};

inline constexpr FProp Props[] = {
	{0x01000075, TEXT("hide_roll")},
	{0x01000C00, TEXT("sleeping_mat")},
	{0x02000FB4, TEXT("backpack")},
	{0x0100069A, TEXT("hay")},
	{0x01000E0E, TEXT("hanging_chain")},
	{0x020000F8, TEXT("necklace")},
	{0x02000179, TEXT("sapphire")},
	{0x020001C0, TEXT("short_rail")},
	{0x0200022D, TEXT("long_rail")},
};

/** Whether a model takes a trade prop, so any cell placing it loads the set. */
inline bool IsTradeProp(uint32 ModelId)
{
	for (const FProp& Prop : Props)
	{
		if (Prop.Model == ModelId) { return true; }
	}
	return false;
}

inline FString AssetPath(const TCHAR* Name)
{
	return FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_")) + Name;
}

// Stationary placements only: inventory/equipped items retain their presentation. A prop is
// replaced wherever its setup is placed, town or dungeon (#7845): the hay alone is the commonest
// dungeon floor prop (4,700 straw piles in 239 dungeons). A custom world's caller admits only a
// setup whose record matches retail (UAcWorldStreamer::CanDressSharedBuilding).
void Attach(UStaticMeshComponent& Source, uint32 ModelId);
}

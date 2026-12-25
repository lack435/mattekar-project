#include "AcWinterStone.h"

#include "Algo/BinarySearch.h"
#include "Misc/Parse.h"

// Sorted. Lugian halls and forts, castle walls and their leaning feet, the battered foot of Sho houses, Tumerok and
// Gharu'ndim blockwork, Empyrean walls, pyramids, spires and ruins, and the rock some halls and caves are cut from.
static constexpr uint32 StoneSurfaces[] = {
	0x08000011, 0x08000230, 0x08000232, 0x08000233, 0x0800032B, 0x0800036A, 0x0800037D, 0x080003ED,
	0x080003F8, 0x08000426, 0x0800055F, 0x08000567, 0x080005B8, 0x08000637, 0x080006B6, 0x080006B7,
	0x080006C0, 0x080006C3, 0x080006CA, 0x080006D4, 0x080006D5, 0x080006DE, 0x0800070F, 0x08000725,
	0x08000761, 0x08000772, 0x08000783, 0x08000784, 0x08000785, 0x08000786, 0x080007AC, 0x080007AE,
	0x080007B6, 0x080007B9, 0x080007BA, 0x08000836, 0x08000838, 0x0800083F, 0x0800086E, 0x08000870,
	0x08000877, 0x08000893, 0x08000AA0, 0x08000B0E, 0x08000B4F, 0x08000B5A, 0x08000B5B, 0x08000B5F,
	0x08000B60, 0x08000B61, 0x08000B65, 0x08000B9C, 0x08000B9F, 0x08000BB8, 0x08000BD0, 0x08000BD1,
	0x08000BD5, 0x08000C02, 0x0800125F, 0x08001274, 0x08001275, 0x0800185F,
};

bool AcWinterStone::IsStoneSurface(uint32 SurfaceId)
{
	return Algo::BinarySearch(StoneSurfaces, SurfaceId) != INDEX_NONE;
}

bool AcWinterStone::IsStoneSlot(FStringView SlotName)
{
	static constexpr FStringView Prefix = TEXTVIEW("surface_0x");
	return SlotName.StartsWith(Prefix) && IsStoneSurface(FParse::HexNumber(*FString(SlotName.RightChop(Prefix.Len()))));
}

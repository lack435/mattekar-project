#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Math/Transform.h"

class UStaticMesh;

/**
 * The parts whose World Art model may stand in for them inside a composite Setup (UAcAuthoredCompositeComponent).
 * A catalog binding on a part's GfxObj replaces it where it is placed alone. Inside a Setup it must also fit the
 * retail parts beside it, so a part joins this list once someone has looked at it there (#9114).
 */
namespace AcCompositePartArt
{
	inline bool IsPart(uint32 GfxId)
	{
		switch (GfxId)
		{
		// The basalt cones under the 2C30-2D31 platforms. Their crystals stay retail.
		case 0x01004D3B: // 02001BEE, 02001BF1
		case 0x01004D41: // 02001BF7
		case 0x01004D42: // 02001BF4
		case 0x01004D43: // 02001BF5
		case 0x01004D44: // 02001BF8
		case 0x01004D45: // 02001BF6
		// The herb sprig on the alchemist's table, beside retail flasks and a retail mortar.
		case 0x01003693: // 020012A0
		// The hide standard, behind its retail skull crest. Carried clan banners share the part; their recolour keeps
		// them whole, so each shows its own device (#9127).
		case 0x010026BB: // 02000B01
			return true;
		default:
			return false;
		}
	}

	/**
	 * How Mesh sits in the part's own frame. Identity unless Mesh is a World Art model that has to be fitted to the
	 * retail parts around it; the retail mesh a part falls back to is never moved.
	 */
	FTransform Fit(uint32 GfxId, const UStaticMesh& Mesh);

	/**
	 * Adds a placed model to Models once, and with a composite Setup the parts of it that are on the list: they
	 * resolve through the same mesh cache, so they stay resident with their Setup.
	 */
	void AddModels(uint32 ModelId, TSet<uint32>& Seen, TArray<uint32>& Models);
}

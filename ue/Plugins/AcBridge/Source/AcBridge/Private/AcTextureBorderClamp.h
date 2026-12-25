#pragma once

#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class UTexture2D;

/** Where one corner of a drawn triangle sits and what it samples. */
struct FAcTextureCorner
{
	FVector3f Position = FVector3f::ZeroVector;
	FVector2f Uv = FVector2f::ZeroVector;
};

/**
 * The texture axes a material slot should clamp rather than wrap (issue #9501). A head is cut into strips
 * whose texture coordinates end exactly on 0 and 1; with wrapping, filtering mixes the opposite edge into
 * that border and draws a line between two strips.
 */
struct FAcTextureBorderClamp
{
	bool bU = false;
	bool bV = false;

	/** An axis clamps when the corners stay inside the texture and do not meet themselves around the part, as a
	 *  sleeve's do, where wrapping is what hides the join. */
	static FAcTextureBorderClamp Find(TConstArrayView<FAcTextureCorner> Corners);
	/** The clamp for a texture that both uses share: an axis either one wraps, wraps. */
	FAcTextureBorderClamp Combine(const FAcTextureBorderClamp& Other) const { return { bU && Other.bU, bV && Other.bV }; }
	/** Call before the texture's UpdateResource. */
	void ApplyTo(UTexture2D& Texture) const;
	/** The two axes as bits, for a cache key. */
	uint32 GetKey() const { return (bU ? 1u : 0u) | (bV ? 2u : 0u); }
};

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

class UTexture2D;

/**
 * Issue #9946: a saved authored texture under /Game/Mattekar/Rendition must not slip in as uncompressed
 * B8G8R8A8 because UE's TextureFactory defaulted a non-power-of-two import to TC_EditorIcon or because a
 * non-multiple-of-four size with PowerOfTwoMode=None silently fell back from a block-compressed setting
 * (TC_Default, TC_Normalmap, TC_Masks, TC_BC7, TC_Alpha) to PF_B8G8R8A8.
 *
 * UI textures (TEXTUREGROUP_UI), the 18 raw maps audited in PR #9402, and textures carrying the package
 * metadata tag MetadataTag with a non-empty reason are exempt.
 */
namespace AcRenditionTextureCompression
{
	/** The opt-out tag; its value is why the texture stays uncompressed. */
	extern const FName MetadataTag;
	/** True when the package path is on the explicit exemption list (PR #9402 raw maps and deferred art-lab assets). */
	bool IsExemptPackage(const FString& PackageName);
	/** Empty when the texture is properly compressed or exempt; otherwise a clear explanation for refusing save. */
	FString Check(UTexture2D& Texture);
}

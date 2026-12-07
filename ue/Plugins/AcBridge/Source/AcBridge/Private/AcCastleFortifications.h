#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
namespace AcTownDecorationAssets { enum class ESet : uint8; }

namespace AcCastleFortifications
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CastleFortifications/");
inline constexpr uint32 WallId = 0x01002CDE;
bool IsSupported(uint32 ModelOrShape);
TOptional<AcTownDecorationAssets::ESet> RequiredSet(uint32 ModelOrShape);
TArray<FSoftObjectPath> AssetPaths(AcTownDecorationAssets::ESet Set);
void Attach(UStaticMeshComponent& Source, uint32 ModelOrShape);
/** The wall torches Attach mounts on a source, in its frame. The interior light system counts their
 *  flames as lights the room already has (#3640); interior_light_recipe.json kit_torches mirrors them. */
TArray<FTransform> TorchMounts(uint32 ModelOrShape);
/** TorchMounts where Attach shows them: none while the source's bundle is missing or incomplete. */
TArray<FTransform> ShownTorchMounts(uint32 ModelOrShape);
}

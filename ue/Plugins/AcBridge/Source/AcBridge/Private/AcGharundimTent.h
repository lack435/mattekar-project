#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcGharundimTent
{
inline constexpr uint32 ExteriorId = 0x01000F06;
inline constexpr uint32 VariantAExteriorId = 0x01000EDC;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TentF06/");
enum class EVariant : uint8 { None, A, B };
EVariant VariantFor(uint32 Identity);
bool IsSupported(uint32 Identity);
bool IsExterior(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths(EVariant Variant);
// Native owners retain collision and visibility ownership; admit only the complete saved kit.
UStaticMeshComponent* Attach(UStaticMeshComponent& Source, uint32 Identity);
}

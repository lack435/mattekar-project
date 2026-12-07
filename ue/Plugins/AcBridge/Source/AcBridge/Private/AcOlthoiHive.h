#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;
struct FAcEnvCell;

namespace AcOlthoiHive
{
enum class EProfile : uint8 { None, Corner, Cross, MouthA, MouthB, CornerRoof, CrossRoof, MouthRoof, FlatCrown };
inline const FName FlatCrown(TEXT("FlatCrown"));
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/");
EProfile Profile(const FAcEnvCell& Cell);
bool IsStyled(const FAcEnvCell& Cell);
FName Select(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
TArray<FSoftObjectPath> AssetPaths();
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}

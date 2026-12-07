#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class UStaticMeshComponent;

namespace AcArcanum
{
inline bool IsExterior(uint32 Identity) { return Identity == 0x01002383 || Identity == 0x0100228B || Identity == 0x0100222F; }
inline bool IsRoom(uint32 Identity)
{
	return (Identity >= 0x04EC0000 && Identity <= 0x04EC001B) ||
		(Identity >= 0x04D00000 && Identity <= 0x04D00007) ||
		(Identity >= 0x04C60000 && Identity <= 0x04C60006);
}
TArray<FString> Geometry(uint32 Identity);
TArray<FSoftObjectPath> AssetPaths();
bool AttachExterior(UStaticMeshComponent& Source, uint32 Identity);
void AttachRoom(UStaticMeshComponent& Source, uint32 Identity,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces);
}

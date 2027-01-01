#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"

class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;

namespace AcAncientSanctuary
{
inline constexpr uint32 ExteriorId = 0x01000F69;
inline constexpr uint32 TabletId = 0x02000417;
inline constexpr const TCHAR* TrialRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Holtburg/");
bool IsTrialEnabled();
TOptional<FTransform> BunkerTorchMount(uint32 Shape);
void AttachBunkerTorches(UStaticMeshComponent& Source, uint32 Shape, uint32 CellId);
inline constexpr uint32 ChamberHead = 0x0100286C;
inline constexpr uint32 RefugeHead = 0x0100286D;
inline bool UsesFortSampleTrial(uint32 Identity)
{
	// Built rooms, including the mixed rock/masonry thresholds at 0A and 12.
	return ((Identity >= 0x03E20002 && Identity <= 0x03E20005) ||
		(Identity >= 0x03E20008 && Identity <= 0x03E2000B) ||
		Identity == 0x03E2000F || Identity == 0x03E20011 || Identity == 0x03E20012 ||
		(Identity >= 0x03E20017 && Identity <= 0x03E20020)) && IsTrialEnabled();
}
const TCHAR* FortMasonryName(uint32 Surface);
inline bool UsesPassageTrial(uint32 Identity)
{
	return (Identity == ChamberHead || Identity == RefugeHead ||
		Identity == 0x050D0000 || Identity == 0x050D0001 ||
		Identity == 0x050E0000 || Identity == 0x050E0001 || Identity == 0x050E0002 ||
		Identity == 0x050E0003 || Identity == 0x050E0004 ||
		UsesFortSampleTrial(Identity)) && IsTrialEnabled();
}
UMaterialInterface* PassageLining(uint32 Shape, uint32 Surface, uint32 CellId = 0);
TArray<FSoftObjectPath> PassageAssetPaths();
inline constexpr uint32 StandingHead = 0x020003B1;
inline constexpr uint32 LeaningHead = 0x020003B2;
inline bool UsesHeadTrial(uint32 Model)
{
	return (Model == StandingHead || Model == LeaningHead) && IsTrialEnabled();
}
UStaticMesh* ResolveHead(uint32 Model, UStaticMesh* Source);
bool IsSupported(uint32 ModelOrShape);
TArray<const TCHAR*> TrialMeshNames(uint32 Model);
TArray<const TCHAR*> MeshNames(uint32 Model);
/** Attach the authored parts for Model; OutParts, when given, receives the parts added now. */
bool AttachExterior(UStaticMeshComponent& Source, uint32 Model, TArray<UStaticMeshComponent*>* OutParts = nullptr);
void AttachRoom(UStaticMeshComponent& Source, uint32 Shape);
}

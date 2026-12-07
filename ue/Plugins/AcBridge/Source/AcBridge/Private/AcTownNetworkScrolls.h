#pragma once

#include "Components/ActorComponent.h"
#include "UObject/SoftObjectPath.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcTownNetworkScrolls.generated.h"

class ULightComponent;
class UMeshComponent;

// The Town Network's destination signs (docs/remastered-signs.md): one Setup per destination. Under
// Remastered World Art each town-name scroll's name panel shows its remastered painting on the front and
// plain parchment behind, and each creature or landmark sign's framed canvas shows its remastered portrait.
// Every one of them has a retail light marker hanging about a metre in front of it, which our lighting turns
// into a white blank; LampScale dims that marker in every World Art mode.
namespace AcTownNetworkScrolls
{
inline constexpr uint32 FirstSetupId = 0x02001979;
inline constexpr uint32 LastSetupId = 0x020019F3;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/TownNetworkScrolls/");
bool IsSignSetup(uint32 SetupId);
/** The painting of a town-name scroll's name Surface or a sign's picture Surface, else an empty path. */
FSoftObjectPath PaintingPath(uint32 Surface);
/** True for a creature or landmark sign's picture Surface: a single-sided canvas with no plain back. */
bool IsPortrait(uint32 Surface);
/** Register Source's sign for LampScale and, under Remastered World Art, show its painting on the name
 *  panel. A painting not resident yet is loaded first; the panel keeps its retail art until it lands. */
void Attach(UMeshComponent& Source, uint32 SetupId);
/** The intensity factor for a retail light marker: ac.TownNetworkScrollLampScale when it hangs in front
 *  of a resident Town Network sign, else 1. */
float LampScale(const ULightComponent& Light);
/** ac.TownNetworkScrollLampScale as LampScale applies it, so a light service can tell when it moved. */
float ConfiguredLampScale();
}

/** The mirror's one hook for a mirrored object's town sign art: its town banner (AcTownBanners) or its
 *  Town Network scroll. */
namespace AcTownSigns
{
void Attach(UMeshComponent& Source, uint32 SetupId);
}

/** Holds one scroll painting's async load and finishes the scroll's attachment when it lands. */
UCLASS()
class UAcTownNetworkScrollLoadComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcTownNetworkScrollLoadComponent();
	static void Start(UMeshComponent& Source, const FSoftObjectPath& Painting);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	FAcPresentationAssetLoad Load;
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
};

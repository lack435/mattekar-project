#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcTownBanners.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;
class UTexture;

// The remastered town banners (docs/remastered-signs.md): each town's banner Setup carries its own
// art on one retail Surface no other banner uses, and under Remastered World Art that slot shows the
// remastered painting. Holtburg's banner has its own presentation (UAcHoltburgCommonPropComponent).
namespace AcTownBanners
{
inline constexpr uint32 FirstSetupId = 0x020006D7;
inline constexpr uint32 LastSetupId = 0x020006F1;
inline constexpr uint32 HoltburgSetupId = 0x020006EF;
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/TownBanners/");
bool IsBannerSetup(uint32 SetupId);
/** The painting of every banner surface. */
TArray<FSoftObjectPath> AssetPaths();
/** The painting of Surface, or an empty path when Surface is no town banner's own art. */
FSoftObjectPath PaintingPath(uint32 Surface);
/** Under Remastered World Art, show the painting on Source's banner art slot. A painting that is not
 *  resident yet is loaded first; the slot keeps its retail art until it lands. */
void Attach(UMeshComponent& Source, uint32 SetupId);
/** The slot's own material with the painting as its base color, so retail shading, weather and tier
 *  carry over. Null when Original is no material instance or base material. */
UMaterialInstanceDynamic* MakeMaterial(UMaterialInterface& Original, UTexture& Painting, UObject& Outer);
}

/** Holds one banner painting's async load and finishes the banner's attachment when it lands. */
UCLASS()
class UAcTownBannerLoadComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcTownBannerLoadComponent();
	/** Load Painting for Source's banner, once per actor. */
	static void Start(UMeshComponent& Source, uint32 SetupId, const FSoftObjectPath& Painting);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	FAcPresentationAssetLoad Load;
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	uint32 SetupId = 0;
	float WaitedSeconds = 0.0f;
};

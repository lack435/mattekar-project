#pragma once

#include "AcPreparedOverlay.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Templates/UnrealTemplate.h"
#endif

class FAcBiomeCompactCoverageArtifact;
class FAcBiomeFamilyDressingArtifact;
class FAcBiomeGroundFields;

namespace AcWorldSet
{

struct FBiomeTiers
{
	TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Coverage;
	TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Dressing;
	TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> Fields;
};

// One admitted set for the current world source. An empty root uses Local.
const FString& GetTierRoot();
const FString& GetSourceIdentity();
// The DAT folder that source was read from.
const FString& GetDatDirectory();
bool IsRetailWorld();
// The world's portal DAT, with the server's patches, is a Dark Destiny release.
bool IsDarkDestinyWorld();
FSimpleMulticastDelegate& OnSourceChanged();
void RefreshSource(const FString& SessionDatDirectory = {});
// The admitted set under an installed Rendition folder for a DAT source. A server's patches (BaseSource names the
// DATs under them) without a set of their own yet take the installed one over the same DATs that covers most (#10013).
// OutRecords are the patched records it was baked from; unset when it was baked from the server's whole DATs.
FString FindTierRoot(const FString& Rendition, const FString& Source, const FString& BaseSource,
	TOptional<FAcPreparedOverlay>& OutRecords);
// The set was baked from the landblock's current heights and ground types. Its cover would not fit any other land.
bool CoversLandblock(uint32 LandblockWord);
// And from its current objects: otherwise the cover also grows where a newer one stands.
bool CoversObjects(uint32 LandblockWord);
// The set was baked with the objects of the landblock that this content was prepared with.
bool WasBakedWithObjectsOf(const FAcPreparedOverlay& Prepared, uint32 LandblockWord);
#if WITH_EDITOR
// Call once the session's content is selected: warns when no custom slot matched and retail scenery draws (#9088).
void WarnIfCustomWorldDrawsRetailScenery(const FString& SessionDatDirectory);
#endif
FBiomeTiers LoadBiomeTiers(const FString& TierRoot);

#if WITH_DEV_AUTOMATION_TESTS
// Synthetic placements declare their world for the synchronous presentation checks.
class FScopedRetailWorldForTest final
{
public:
	explicit FScopedRetailWorldForTest(bool bIsRetail = true);

private:
	TGuardValue<TOptional<bool>> RetailWorld;
};
#endif

}

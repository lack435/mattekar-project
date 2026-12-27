#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Optional.h"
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

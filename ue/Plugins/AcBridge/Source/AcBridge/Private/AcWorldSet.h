#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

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
bool IsRetailWorld();
FSimpleMulticastDelegate& OnSourceChanged();
void RefreshSource(const FString& SessionDatDirectory = {});
FBiomeTiers LoadBiomeTiers(const FString& TierRoot);

}

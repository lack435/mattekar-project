#pragma once

#include "AcMusicParameters.h"
#include "Components/SynthComponent.h"
#include "Containers/Set.h"
#include "Templates/SharedPointer.h"
#include "AcMusicSynthComponent.generated.h"

struct FAcMusicSharedState;
struct FAcMusicStreamStats;

UCLASS(Transient)
class ACBRIDGE_API UAcMusicSynthComponent final : public USynthComponent
{
	GENERATED_BODY()

public:
	UAcMusicSynthComponent(const FObjectInitializer& ObjectInitializer);
	void SetParameters(const FAcMusicParameters& Parameters);
	FAcMusicDiagnostics GetDiagnostics() const;
	FAcMusicStreamStats GetStreamStats() const;

private:
	void OnRegister() override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& InParameters) override;
	TSharedPtr<FAcMusicSharedState, ESPMode::ThreadSafe> SharedState = nullptr;
	// The shipped bank loads once per component; re-registering reuses it, so a bank is
	// never replaced (and never freed) under the audio thread.
	bool bSampleBankRequested = false;
	// The instrument and pitch of each missing note logged; it outlives a replaced generator's renderer.
	TSet<uint32> LoggedMissingNotes;
};

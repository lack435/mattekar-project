#pragma once

#include "AcDomain.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "AcRetailEffectsDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcMagicDomain;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;

USTRUCT()
struct FAcRetailEffectsPage
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TArray<int64> RowSpells;
	int64 SelectedSpell = 0;
	TOptional<int64> Generation;
	double NextRefreshSeconds = 0.0;
	bool bDisplayDurations = true;
};

/** The two enchantment pages of the Original View panels window. */
UCLASS()
class ACBRIDGE_API UAcRetailEffectsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaTime) override;
	void OnBridgeLost() override;

	bool HasEffects(bool bBeneficial) const;
	void TogglePage(bool bBeneficial);

private:
	FAcRetailEffectsPage& GetPage(bool bBeneficial) { return bBeneficial ? BeneficialPage : HarmfulPage; }
	void ClosePage(bool bBeneficial);
	void ReleasePages();
	bool BuildPage(bool bBeneficial, const IAcOriginalViewUiAppearance& Appearance);
	void HostPage(bool bBeneficial, UAcRetailUiDomain& Host);
	void RefreshPage(bool bBeneficial, const UAcMagicDomain& Magic);
	void SelectRow(bool bBeneficial, uint32 ListId, int32 Index);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	FAcRetailEffectsPage BeneficialPage;
	UPROPERTY(Transient)
	FAcRetailEffectsPage HarmfulPage;
	TOptional<bool> ActiveBeneficialPage;
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	uint32 PlayerId = 0;
	uint32 BridgeEpoch = 0;
};

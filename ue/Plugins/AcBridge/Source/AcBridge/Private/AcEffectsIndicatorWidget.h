#pragma once

#include "AcCharacterModel.h"
#include "AcHudPanel.h"
#include "AcMagicEffectOrder.h"
#include "AcEffectsIndicatorWidget.generated.h"

class UAcMagicDomain;
class UAcMagicModel;
class UAcUiButton;
class UBorder;
class UTextBlock;
struct FAcUiPayload;

/**
 * ADR 0046 P4-6 (#2220): the HUD's effects indicator in the Effects zone under the vitals, retail's
 * helpful and harmful indicators with their counts. Two kit buttons (EffectsBeneficial,
 * EffectsHarmful), each a dot in its tone and the count, dimmed at zero; a tooltip gives the count
 * and the soonest-ending effect of that kind. A click opens Magic on its Effects tab with that
 * filter, and a click while Magic shows that filter closes it. Hidden while the Magic model is not
 * valid. UAcMagicDomain owns it in world.
 *
 * #3311: after them, while the player carries vitae, retail's vitae indicator (EffectsVitae): a chip on
 * the buttons' plate with a red-and-gold asterisk and the share lost ("-15%"). It is not a button (there
 * is nothing to do about vitae); its tooltip says what retail's Vitae panel says.
 */
UCLASS()
class ACBRIDGE_API UAcEffectsIndicatorWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/** The filter each indicator opens, as the Magic window's Effects filter numbers them. */
	static constexpr int32 BeneficialFilter = 1;
	static constexpr int32 HarmfulFilter = 2;

	UAcEffectsIndicatorWidget(const FObjectInitializer& ObjectInitializer);

	/** Show the domain's model and send clicks to it (null detaches). */
	void SetMagicDomain(UAcMagicDomain* InDomain);
	/** The character whose vitae the vitae indicator shows (null detaches). */
	void SetCharacterModel(UAcCharacterModel* InModel);

	const AcMagicEffectOrder::FCounts& GetCountsForDiagnostics() const { return Counts; }
	/** The indicator for BeneficialFilter or HarmfulFilter, once built; null for any other filter. */
	UAcUiButton* GetIndicator(int32 Filter) const;
	/** What the indicator's tooltip (and a screen reader) says now. */
	FText GetIndicatorTooltip(int32 Filter) const;
	/** The indicator is dimmed: no effect of its kind is on the player. */
	bool IsIndicatorDimmed(int32 Filter) const;
	/** The vitae indicator, once built; it shows only while the player carries vitae. */
	UWidget* GetVitaeIndicator() const;
	bool IsVitaeIndicatorShown() const;
	/** The vitae indicator's label ("-15%") and what its tooltip says now. */
	FText GetVitaeLabel() const;
	FText GetVitaeTooltip() const;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	UFUNCTION()
	void HandleModelChanged();
	void HandleIndicatorClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** Count the model's effects, then show or hide the panel and repaint the indicators. */
	void Refresh();
	/** The dots' and counts' colours and the tooltips, from the counts and the current contrast. */
	void Paint();
	/** One indicator under its tooling name: a kit button with the dot over its leading edge. */
	UWidget* BuildIndicator(FName Name, int32 Filter, TObjectPtr<UAcUiButton>& OutButton, TObjectPtr<UBorder>& OutDot);
	/** The vitae chip: the buttons' plate, the asterisk and the share lost, its tooltip on the plate. */
	UWidget* BuildVitaeIndicator();
	/** Show or hide the vitae chip and repaint it, its plate and its tooltip from the character's vitae. */
	void PaintVitae();
	UFUNCTION()
	void HandleCharacterChanged();
	/** Seconds since the model's snapshot arrived, which its effects' time left is measured from. */
	float GetElapsedSeconds() const;

	UPROPERTY(Transient)
	TObjectPtr<UAcMagicDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMagicModel> Model = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> BeneficialButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> HarmfulButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> BeneficialDot = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> HarmfulDot = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterModel> CharacterModel = nullptr;
	/** The vitae chip's box (shown or collapsed), its plate, its asterisk's disc and three strokes, and its label. */
	UPROPERTY(Transient)
	TObjectPtr<UWidget> VitaeBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> VitaePlate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> VitaeDisc = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> VitaeStrokes;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> VitaeLabel = nullptr;

	AcMagicEffectOrder::FCounts Counts;
	/** The vitae the chip shows: the character's, or none without a character. */
	FAcCharacterVitae Vitae;
	/** The whole second of elapsed time the tooltips were written for (their time left counts down). */
	int32 PaintedSecond = INDEX_NONE;
	FDelegateHandle PresentationRefreshHandle;
	/** ADR 0046 P5-1: Edit HUD shows the indicators (at zero) before the spellbook arrives. */
	FDelegateHandle EditHudChangedHandle;
};

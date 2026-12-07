#pragma once

#include "Components/Widget.h"
#include "Kit/AcUiKitTypes.h"
#include "Styling/SlateBrush.h"

#include "AcUiCurrency.generated.h"

class SBox;
class SImage;
class STextBlock;
class UTexture2D;

/**
 * ADR 0046 P3 kit: an amount of money. The grouped number ("1,234,567", its sign kept) in the
 * functional face, then its currency's icon (16 layout units, which Text Scale leaves alone). With
 * no icon the amount is followed by a muted unit label instead ("1,200 pyreals"), so a currency whose
 * art is not known still reads. SetCurrencyName names the currency for the tooltip ("Pyreals").
 * SetTone colours the number (a total the player cannot afford reads as a warning).
 *
 * It shows; it takes no clicks. Repaints itself on a High Contrast, Text Scale or theme change. Name
 * it `<Window><Control>` (VendorPurse). Stable (ADR 0046 Contracts: its reflected surface changes
 * only additively).
 */
UCLASS(meta = (DisplayName = "Currency (Mattekar)"))
class ACBRIDGE_API UAcUiCurrency : public UWidget
{
	GENERATED_BODY()

public:
	UAcUiCurrency(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Currency")
	void SetAmount(int64 InAmount);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Currency")
	int64 GetAmount() const { return Amount; }

	/** The amount as it shows (FormatAmount). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Currency")
	FText GetAmountText() const { return FormatAmount(Amount); }

	/** The currency's icon after the amount; null shows the unit label instead. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Currency")
	void SetIcon(UTexture2D* InIcon);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Currency")
	UTexture2D* GetIcon() const;

	/** What follows the amount when there is no icon ("pyreals"), muted. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Currency")
	void SetUnitLabel(const FText& InUnitLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Currency")
	FText GetUnitLabel() const { return UnitLabel; }

	/** The currency's name, which the tooltip says ("Pyreals"); empty: no tooltip. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Currency")
	void SetCurrencyName(const FText& InCurrencyName);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Currency")
	FText GetCurrencyName() const { return CurrencyName; }

	/** The meaning the number carries, which decides its colour (Normal by default). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Currency")
	void SetTone(EAcUiTone InTone);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Currency")
	EAcUiTone GetTone() const { return Tone; }

	/** The unit label shows (there is no icon and the label is not empty). */
	bool IsShowingUnitLabel() const { return GetIcon() == nullptr && !UnitLabel.IsEmpty(); }

	/** An amount as the kit shows money: grouped by the culture, its sign kept. Pure. */
	static FText FormatAmount(int64 InAmount);

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the number, the icon or the unit label from the theme, contrast and Text Scale. */
	void ApplyTheme();

	UPROPERTY(EditAnywhere, Category = "Currency", meta = (AllowPrivateAccess = "true"))
	int64 Amount = 0;

	UPROPERTY(EditAnywhere, Category = "Currency", meta = (AllowPrivateAccess = "true"))
	FText UnitLabel;

	UPROPERTY(EditAnywhere, Category = "Currency", meta = (AllowPrivateAccess = "true"))
	FText CurrencyName;

	UPROPERTY(EditAnywhere, Category = "Currency", meta = (AllowPrivateAccess = "true"))
	EAcUiTone Tone = EAcUiTone::Normal;

	/** The icon's brush (it holds the texture while the control shows it). */
	UPROPERTY(Transient)
	FSlateBrush IconBrush;

	TSharedPtr<STextBlock> AmountBlock;
	TSharedPtr<SBox> IconBox;
	TSharedPtr<SImage> IconImage;
	TSharedPtr<STextBlock> UnitBlock;
	FDelegateHandle PresentationRefreshHandle;
};

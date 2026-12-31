#pragma once

#include "AcHudPanel.h"
#include "AcLinkStatusText.h"
#include "Styling/SlateBrush.h"
#include "AcLinkStatusWidget.generated.h"

class UBorder;
class UAcLinkStatusModel;

/**
 * ADR 0039 / ADR 0046 P4-5: the link status dot in the HUD's LinkStatus zone, the radar's empty top-right corner (#2248). A
 * 12 px dot on a 24x24 inset plate, coloured by its band (green, yellow, red, grey), with the System
 * Menu's line and details as its tooltip and accessible text. UAcLinkStatusDomain owns and refreshes it.
 */
UCLASS()
class ACBRIDGE_API UAcLinkStatusWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcLinkStatusWidget(const FObjectInitializer& ObjectInitializer);

	/** Show the model's status (null reads as unavailable). */
	void ShowStatus(const UAcLinkStatusModel* Model);

	EAcLinkStatusBand GetBandForDiagnostics() const { return Status.Band; }
	const FAcLinkStatusText& GetStatusForDiagnostics() const { return Status; }
	/** The text its tooltip shows: the System Menu's line, then its details. */
	FText GetTooltipText() const;
	/** The dot's colour now (its band's palette role in the current contrast). */
	FLinearColor GetDotColorForDiagnostics() const;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;

private:
	void ApplyToDot();

	/** The inset plate under the dot: it takes the hover that shows the tooltip. */
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Dot = nullptr;

	FAcLinkStatusText Status;
};

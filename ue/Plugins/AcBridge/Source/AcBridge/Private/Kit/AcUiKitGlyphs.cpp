#include "Kit/AcUiKitGlyphs.h"

#include "Components/TextBlock.h"
#include "Kit/AcUiButton.h"

/** The stepper's arrow Glyph as Button's label, turned a quarter clockwise about its centre. */
static void AcUiKitSetTurnedGlyph(UAcUiButton& Button, const TCHAR* Glyph)
{
	Button.SetLabel(FText::AsCultureInvariant(Glyph));
	if (UTextBlock* Label = Button.GetLabelText())
	{
		Label->SetRenderTransformPivot(FVector2D(0.5, 0.5));
		Label->SetRenderTransformAngle(AcUiKitGlyphs::StepTurnDegrees);
	}
}

namespace AcUiKitGlyphs
{
	void SetStepDown(UAcUiButton& Button)
	{
		AcUiKitSetTurnedGlyph(Button, TEXT(">"));
	}

	void SetStepUp(UAcUiButton& Button)
	{
		AcUiKitSetTurnedGlyph(Button, TEXT("<"));
	}

	void SetDisclosure(UAcUiButton& Button, bool bOpen)
	{
		// Folded, an arrow down (there is more below); open, an arrow up (fold it away): a drawer pull's.
		AcUiKitSetTurnedGlyph(Button, bOpen ? TEXT("<") : TEXT(">"));
	}
}

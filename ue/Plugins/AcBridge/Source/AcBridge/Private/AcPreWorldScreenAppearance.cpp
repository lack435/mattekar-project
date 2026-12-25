// Pre-world character creation: the Appearance page's pickers (#2156). UAcPreWorldScreen is declared once in the
// public header and implemented across several translation units; this one carries the screen's side of the
// appearance editor (UAcAppearanceEditor, #2903), which builds the swatches under each colour row and the shade
// stops under each shade row: the colours it paints from, and where its steps and clicks go (the domain's draft).
// Each swatch shows its colour at the current shade (the user's call, Q3), each stop the palette the client picks
// there; both are mouse-only, and the steppers above them stay the keyboard's and controller's way through the same
// choices.

#include "AcPreWorldScreen.h"

#include "AcAppearanceEditorRows.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"

const FAcPreWorldArtAppearance* UAcPreWorldScreen::GetCreationAppearance() const
{
	if (AppearanceOverride.IsValid())
	{
		return AppearanceOverride.Get();
	}
	return PreWorldArt != nullptr ? &PreWorldArt->GetAppearance() : nullptr;
}

bool UAcPreWorldScreen::GatherAppearancePicker(
	EAcPreWorldCreationField Field, FAcPreWorldAppearancePicker& OutPicker) const
{
	OutPicker = FAcPreWorldAppearancePicker();
	const UAcPreWorldModel* Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	if (!Model || !Model->HasCreationCatalog() || !Model->HasCreationState())
	{
		return false;
	}
	return AcAppearanceEditorRows::GatherPicker(Model->GetCreationCatalog(), Domain->GetPresentedCreation(),
		GetCreationAppearance(), Field, OutPicker);
}

void UAcPreWorldScreen::HandleAppearanceChoose(EAcPreWorldCreationField Field, int32 Value)
{
	// The draft shows the colour at once and sends it when the mailbox is free; the swatch already chosen sends
	// nothing (ADR 0020 optimistic draft).
	FrameCreationField(Field);
	if (Domain != nullptr)
	{
		Domain->ChooseCreation(Field, Value);
	}
}

void UAcPreWorldScreen::HandleAppearanceShade(EAcPreWorldCreationField Field, float Shade)
{
	FrameCreationField(Field);
	if (Domain != nullptr)
	{
		Domain->ChooseCreationShade(Field, Shade);
	}
}

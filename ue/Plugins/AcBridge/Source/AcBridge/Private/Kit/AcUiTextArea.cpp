#include "Kit/AcUiTextArea.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitStyle.h"

#include "Widgets/Input/SMultiLineEditableTextBox.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiTextArea::UAcUiTextArea(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Notes read as paragraphs; a designer may still turn wrapping off.
	SetAutoWrapText(true);
}

void UAcUiTextArea::SetSurface(EAcUiSurface InSurface)
{
	Surface = InSurface;
	ApplyTheme();
}

TSharedRef<SWidget> UAcUiTextArea::RebuildWidget()
{
	// Painted before the engine builds the box, which takes the style's address (the widget's own).
	ApplyTheme();
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the area (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	return Built;
}

void UAcUiTextArea::SynchronizeProperties()
{
	// The engine re-points the Slate box at WidgetStyle here; the theme's paint goes in first.
	ApplyTheme();
	Super::SynchronizeProperties();
}

void UAcUiTextArea::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	WidgetStyle = AcUiKitStyle::MakeTextFieldStyle(AcUiKitStyle::ResolveTextField(bHighContrast, Surface),
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud));
	WidgetStyle.SetScrollBarStyle(AcUiKitStyle::MakeScrollBarStyle(bHighContrast, Surface));
	if (MyEditableTextBlock.IsValid())
	{
		// The box keeps pointers into the style it was given; hand it the widget's own copy again so
		// it reads the new paint (never a temporary, which a live contrast toggle would free).
		MyEditableTextBlock->SetStyle(&WidgetStyle);
	}
}

#if WITH_EDITOR
const FText UAcUiTextArea::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE

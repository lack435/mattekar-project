#include "AcUiKitConformance.h"

#include "AcHudPanel.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableTextBox.h"
#include "Components/MultiLineEditableTextBox.h"
#include "Components/Slider.h"
#include "UObject/Package.h"

namespace AcUiKitConformanceDetail
{
	using AcUiKitConformance::FFinding;

	/** A freshly constructed engine control of each kind the default_style rule compares against. */
	struct FEngineDefaults
	{
		const UButton* Button = NewObject<UButton>(GetTransientPackage());
		const UCheckBox* CheckBox = NewObject<UCheckBox>(GetTransientPackage());
		const UEditableTextBox* TextBox = NewObject<UEditableTextBox>(GetTransientPackage());
		const UMultiLineEditableTextBox* TextArea = NewObject<UMultiLineEditableTextBox>(GetTransientPackage());
	};

	bool IsActionable(const UWidget& Widget)
	{
		return Widget.IsA<UButton>() || Widget.IsA<UCheckBox>() || Widget.IsA<UEditableTextBox>() ||
			Widget.IsA<UMultiLineEditableTextBox>() || Widget.IsA<UComboBoxString>();
	}

	bool IsExactEngineControl(const UWidget& Widget)
	{
		const UClass* Class = Widget.GetClass();
		return Class == UButton::StaticClass() || Class == UCheckBox::StaticClass() ||
			Class == UEditableTextBox::StaticClass() || Class == UMultiLineEditableTextBox::StaticClass() ||
			Class == UComboBoxString::StaticClass() || Class == USlider::StaticClass();
	}

	/** The name ConstructWidget or NewObject gives when none is asked for: <ClassName>_<n>. */
	bool HasGeneratedName(const UWidget& Widget)
	{
		const FName Name = Widget.GetFName();
		return Name.GetNumber() != NAME_NO_NUMBER_INTERNAL &&
			Name.GetPlainNameString() == Widget.GetClass()->GetName();
	}

	/** The rest and hovered brushes are still the engine control's own. */
	bool HasDefaultStyle(const UWidget& Widget, const FEngineDefaults& Defaults)
	{
		if (const UButton* Button = Cast<UButton>(&Widget))
		{
			const FButtonStyle& Style = Button->GetStyle();
			const FButtonStyle& Engine = Defaults.Button->GetStyle();
			return Style.Normal == Engine.Normal && Style.Hovered == Engine.Hovered;
		}
		if (const UCheckBox* CheckBox = Cast<UCheckBox>(&Widget))
		{
			const FCheckBoxStyle& Style = CheckBox->GetWidgetStyle();
			const FCheckBoxStyle& Engine = Defaults.CheckBox->GetWidgetStyle();
			return Style.UncheckedImage == Engine.UncheckedImage && Style.UncheckedHoveredImage == Engine.UncheckedHoveredImage;
		}
		if (const UEditableTextBox* TextBox = Cast<UEditableTextBox>(&Widget))
		{
			const FEditableTextBoxStyle& Style = TextBox->GetWidgetStyle();
			const FEditableTextBoxStyle& Engine = Defaults.TextBox->GetWidgetStyle();
			return Style.BackgroundImageNormal == Engine.BackgroundImageNormal &&
				Style.BackgroundImageHovered == Engine.BackgroundImageHovered;
		}
		if (const UMultiLineEditableTextBox* TextArea = Cast<UMultiLineEditableTextBox>(&Widget))
		{
			const FEditableTextBoxStyle& Style = TextArea->WidgetStyle;
			const FEditableTextBoxStyle& Engine = Defaults.TextArea->WidgetStyle;
			return Style.BackgroundImageNormal == Engine.BackgroundImageNormal &&
				Style.BackgroundImageHovered == Engine.BackgroundImageHovered;
		}
		return false;
	}

	/**
	 * Built for a shell surface (the pre-world, the System Menu and Settings): takes keyboard focus, which a window
	 * never may.
	 */
	bool IsShellFocusable(const UWidget& Widget)
	{
		if (const UAcUiButton* KitButton = Cast<UAcUiButton>(&Widget))
		{
			return KitButton->IsShellFocusable();
		}
		if (const UAcUiStepper* Stepper = Cast<UAcUiStepper>(&Widget))
		{
			return Stepper->IsShellFocusable();
		}
		if (const UAcUiCheckBox* CheckBox = Cast<UAcUiCheckBox>(&Widget))
		{
			return CheckBox->IsShellFocusable();
		}
		if (const UAcUiSlider* Slider = Cast<UAcUiSlider>(&Widget))
		{
			return Slider->IsShellFocusable();
		}
		if (const UAcUiTabStrip* TabStrip = Cast<UAcUiTabStrip>(&Widget))
		{
			return TabStrip->IsShellFocusable();
		}
		if (const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(&Widget))
		{
			return Tab->IsShellFocusable();
		}
		return false;
	}

	void CheckWidget(const UWidget& Widget, const FString& Name, const FEngineDefaults& Defaults, bool bInWindow,
		TArray<FFinding>& Out)
	{
		const auto Add = [&Out, &Name](const TCHAR* Rule) { Out.Add({FName(Rule), Name}); };
		if (IsExactEngineControl(Widget))
		{
			Add(TEXT("engine_class"));
		}
		if (IsActionable(Widget) && HasGeneratedName(Widget))
		{
			Add(TEXT("auto_name"));
		}
		if (const UAcUiButton* KitButton = Cast<UAcUiButton>(&Widget);
			KitButton != nullptr && KitButton->IsGlyphRole() && KitButton->GetAccessibleLabel().IsEmpty())
		{
			Add(TEXT("icon_without_accessible_text"));
		}
		if (HasDefaultStyle(Widget, Defaults))
		{
			Add(TEXT("default_style"));
		}
		if (bInWindow && IsShellFocusable(Widget))
		{
			// ADR 0046 section 6: in-world the keyboard stays with the game; only the shell opts in.
			Add(TEXT("shell_focusable_in_window"));
		}
	}

	void CheckTree(const UWidgetTree& Tree, bool bInWindow, TArray<FFinding>& Out)
	{
		const FEngineDefaults Defaults;
		// A composite's own controls (a frame's title, close control, status line and tabs; a
		// strip's tabs; a stepper's arrows) are not in the tree; each is reported by the name tooling
		// finds it by.
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(Tree, [&Defaults, bInWindow, &Out](UWidget& Widget,
			const FString& Name)
		{
			CheckWidget(Widget, Name, Defaults, bInWindow, Out);
		});
	}
}

namespace AcUiKitConformance
{
	void CheckTree(const UWidgetTree& Tree, TArray<FFinding>& Out)
	{
		AcUiKitConformanceDetail::CheckTree(Tree, false, Out);
	}

	void Check(const UUserWidget& Panel, TArray<FFinding>& Out)
	{
		if (Panel.WidgetTree != nullptr)
		{
			// A HUD panel is a window: none of its controls may take the keyboard as a shell's do.
			AcUiKitConformanceDetail::CheckTree(*Panel.WidgetTree, Panel.IsA<UAcHudPanel>(), Out);
		}
	}
}

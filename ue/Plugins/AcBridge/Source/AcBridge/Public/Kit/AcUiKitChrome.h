#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "UObject/Interface.h"

#include "AcUiKitChrome.generated.h"

class UWidget;
class UWidgetTree;

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UAcUiKitChrome : public UInterface
{
	GENERATED_BODY()
};

/**
 * ADR 0046 P3 kit: a composite that owns controls of its own, outside the panel's widget tree (a
 * window frame's title, close control and tabs; a tab strip's tabs). Interface audio binds those
 * controls, conformance checks them, and tooling finds them by name through this interface, so a
 * composite that does not implement it is silent and cannot be clicked by ac_ui.
 *
 * Names: a control inside a composite is named `<Composite>/<Control>`, one segment per composite
 * level, resolved left to right through FindKitControl (`MagicEffectFilter/Tab2`). The window
 * frame is the exception: its own controls keep their plain names (`WindowClose`, `Tab0`), which
 * always mean the frame's.
 *
 * C++ only, so outside the kit's stability promise (ADR 0046 Contracts).
 */
class ACBRIDGE_API IAcUiKitChrome
{
	GENERATED_BODY()

public:
	/** Each control the composite owns itself (not its panel-supplied content). */
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const = 0;
	/** The composite's own control with this name, or null. By default, the first one visited. */
	virtual UWidget* FindKitControl(FName Name) const;
};

/** Walks over a widget tree that also visit each composite's own controls (IAcUiKitChrome). */
namespace AcUiKitChrome
{
	/** The name separator of a qualified control name (`MagicEffectFilter/Tab2`). */
	inline constexpr TCHAR NameSeparator = TEXT('/');

	/**
	 * Composite's own controls, and theirs in turn where a control is a composite too (depth
	 * first). Nothing when Composite does not implement IAcUiKitChrome.
	 */
	ACBRIDGE_API void ForEachKitControlDeep(const UWidget& Composite, TFunctionRef<void(UWidget&)> Visitor);

	/**
	 * Every widget of Tree (ForEachWidgetAndDescendants), each composite followed by its own
	 * controls (deep): what a panel's interface audio binds when it is constructed.
	 */
	ACBRIDGE_API void ForEachWidgetAndKitControl(const UWidgetTree& Tree, TFunctionRef<void(UWidget&)> Visitor);

	/**
	 * As ForEachWidgetAndKitControl, with the name tooling finds each widget by: its own for a
	 * tree widget or a window frame's control, `<Composite>/<Control>` inside any other composite.
	 */
	ACBRIDGE_API void ForEachNamedWidgetAndKitControl(const UWidgetTree& Tree,
		TFunctionRef<void(UWidget&, const FString&)> Visitor);

	/**
	 * The widget a (possibly qualified) name means in Tree: a plain name is a tree widget, else
	 * the control of that name of WindowFrame (the panel's adopted frame, may be null); a
	 * qualified name starts at a tree widget and descends one segment at a time, through
	 * FindKitControl, else (a nested UUserWidget, such as an action bar slot) through that user
	 * widget's own tree (`SpellSlot0/Slot`). Null when any segment is missing. OutComposites, when
	 * given, receives each composite or user widget passed through, outermost first (their
	 * visibility gates the control's).
	 */
	ACBRIDGE_API UWidget* Resolve(const UWidgetTree& Tree, const UWidget* WindowFrame, const FString& Name,
		TArray<UWidget*>* OutComposites = nullptr);
}

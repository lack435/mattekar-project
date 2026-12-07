#include "Kit/AcUiWindowFrame.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AcAudioDomain.h"
#include "AcHudPanel.h"
#include "AcUiKitConformance.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiColorWheel.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiLevelColumn.h"
#include "Kit/AcUiLevelFrame.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiLabelFit.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

#include "BaseWidgetBlueprint.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "ObjectEditorUtils.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3-31a: the kit designer proof. A Widget Blueprint is built from kit classes the way the
// UMG designer builds one (widgets constructed in the Blueprint's widget tree under explicit names,
// content added to panels, named-slot drops, Details edits written to the reflected properties and
// announced with PostEditChangeProperty, a class default set on the CDO), compiled, instanced and
// presented as a framed mod window. The instance is then held to what a native kit window gets:
// frame adoption, the named slots on the instance's own widgets, the close through the window
// manager, interface audio, tooling reach, both contrasts, conformance and the palette category.
// The Blueprint is transient and never saved. Not covered: a drag from the designer's palette
// (Mattekar.UI.Kit.NotExperimental holds that the palette lists the kit), and the world subsystem's
// automatic audio bind (the same code for a Blueprint and a native panel).

namespace AcUiKitDesignerProofTests
{
	/** A reflected property's C++ type as reflection reports it ("TArray<FText>", "EAcUiButtonRole"). */
	FString ReflectedCppType(const FProperty& Property)
	{
		FString Extended;
		const FString Type = Property.GetCPPType(&Extended, 0);
		return Type + Extended;
	}

	/**
	 * A Details edit: the property must be one the designer shows as editable, of the C++ type the
	 * caller writes (CppType, as reflection names it), and the widget hears the change as it does from
	 * the Details panel.
	 */
	template <typename ValueType>
	bool SetDesignerProperty(FAutomationTestBase& Test, UObject& Object, const TCHAR* Name, const TCHAR* CppType,
		const ValueType& Value)
	{
		FProperty* Property = Object.GetClass()->FindPropertyByName(Name);
		if (!Property || !Property->HasAllPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_EditConst) ||
			Property->GetElementSize() != sizeof(ValueType) || ReflectedCppType(*Property) != CppType)
		{
			Test.AddError(FString::Printf(TEXT("%s.%s is not an editable designer property of type %s (%s)"),
				*Object.GetClass()->GetName(), Name, CppType, Property ? *ReflectedCppType(*Property) : TEXT("missing")));
			return false;
		}
		Object.PreEditChange(Property);
		*Property->ContainerPtrToValuePtr<ValueType>(&Object) = Value;
		FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
		Object.PostEditChangeProperty(ChangedEvent);
		return true;
	}

	FText Text(const TCHAR* Value)
	{
		return FText::FromString(Value);
	}

	/** Build the designer's tree into Tree; false (with errors) when a drop or a Details edit is refused. */
	bool BuildDesignerTree(FAutomationTestBase& Test, UWidgetTree& Tree)
	{
		UCanvasPanel* Root = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("KitProofRoot"));
		Tree.RootWidget = Root;
		UAcUiWindowFrame* Frame = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("KitProofFrame"));
		bool bAdded = true;
		UCanvasPanelSlot* FrameSlot = Root->AddChildToCanvas(Frame);
		bAdded &= Test.TestNotNull(TEXT("the frame drops onto the canvas root"), FrameSlot);
		if (FrameSlot)
		{
			FrameSlot->SetPosition(FVector2D(100.0, 100.0));
			FrameSlot->SetSize(FVector2D(420.0, 360.0));
		}
		UVerticalBox* Body = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("KitProofBody"));
		bAdded &= Test.TestNotNull(TEXT("the body drops into the frame"), Frame->AddChild(Body));
		UAcUiTextField* Search = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
			TEXT("KitProofSearch"));
		UAcUiListRow* Row = Tree.ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), TEXT("KitProofRow"));
		UAcUiCheckBox* Check = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("KitProofCheck"));
		UAcUiStepper* Quantity = Tree.ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(),
			TEXT("KitProofQuantity"));
		for (UWidget* Child : TArray<UWidget*>{Search, Row, Check, Quantity})
		{
			bAdded &= Test.TestNotNull(FString::Printf(TEXT("%s drops into the body"), *Child->GetName()),
				Body->AddChildToVerticalBox(Child));
		}
		// The named slots take one widget each, as a drop on the frame's slot in the designer does.
		UAcUiButton* Settings = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("KitProofSettings"));
		Settings->bIsVariable = true;
		Frame->SetContentForSlot(UAcUiWindowFrame::HeaderActionsSlotName, Settings);
		UAcUiButton* Clear = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("KitProofClear"));
		Frame->SetContentForSlot(UAcUiWindowFrame::FooterActionsSlotName, Clear);

		TArray<FAcUiListColumn> Columns;
		Columns.AddDefaulted(2);
		Columns[1].FixedWidth = 60.0f;
		bool bEdited = bAdded;
		bEdited &= SetDesignerProperty(Test, *Frame, TEXT("Title"), TEXT("FText"), Text(TEXT("Proof")));
		// The frame's tab strip is its instanced subobject: the designer edits it in place.
		bEdited &= SetDesignerProperty(Test, *Frame->GetTabStrip(), TEXT("Labels"), TEXT("TArray<FText>"),
			TArray<FText>{Text(TEXT("Items")), Text(TEXT("Notes"))});
		bEdited &= SetDesignerProperty(Test, *Search, TEXT("Role"), TEXT("EAcUiTextFieldRole"), EAcUiTextFieldRole::Search);
		bEdited &= SetDesignerProperty(Test, *Search, TEXT("Placeholder"), TEXT("FText"), Text(TEXT("Search items")));
		bEdited &= SetDesignerProperty(Test, *Row, TEXT("Columns"), TEXT("TArray<FAcUiListColumn>"), Columns);
		bEdited &= SetDesignerProperty(Test, *Row, TEXT("Cells"), TEXT("TArray<FText>"),
			TArray<FText>{Text(TEXT("Dagger")), Text(TEXT("40"))});
		bEdited &= SetDesignerProperty(Test, *Check, TEXT("Label"), TEXT("FText"), Text(TEXT("Show all")));
		bEdited &= SetDesignerProperty(Test, *Quantity, TEXT("Minimum"), TEXT("int32"), 1);
		bEdited &= SetDesignerProperty(Test, *Quantity, TEXT("Maximum"), TEXT("int32"), 10);
		bEdited &= SetDesignerProperty(Test, *Quantity, TEXT("Value"), TEXT("int32"), 1);
		bEdited &= SetDesignerProperty(Test, *Quantity, TEXT("ValueName"), TEXT("FText"), Text(TEXT("items")));
		bEdited &= SetDesignerProperty(Test, *Settings, TEXT("Role"), TEXT("EAcUiButtonRole"), EAcUiButtonRole::Icon);
		bEdited &= SetDesignerProperty(Test, *Settings, TEXT("Label"), TEXT("FText"), Text(TEXT("*")));
		bEdited &= SetDesignerProperty(Test, *Settings, TEXT("AccessibleLabel"), TEXT("FText"), Text(TEXT("Settings")));
		bEdited &= SetDesignerProperty(Test, *Clear, TEXT("Label"), TEXT("FText"), Text(TEXT("Clear")));
		return bEdited;
	}

	/**
	 * Every public kit widget class the designer's palette can list: a UWidget of this module declared
	 * under Public/Kit/, skipping what the palette never shows (abstract, deprecated, Hidden,
	 * HideDropDown: SPaletteViewModel's own skips).
	 */
	TArray<UClass*> FindPaletteKitClasses()
	{
		TArray<UClass*> KitClasses;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class->IsChildOf(UWidget::StaticClass()) || Class->GetOutermost()->GetName() != TEXT("/Script/AcBridge") ||
				!Class->GetMetaData(TEXT("ModuleRelativePath")).StartsWith(TEXT("Public/Kit/")) ||
				Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Hidden |
					CLASS_HideDropDown))
			{
				continue;
			}
			KitClasses.Add(Class);
		}
		return KitClasses;
	}

	/** The foreground a kit button rests in. */
	FLinearColor RestLabel(const UAcUiButton* Button)
	{
		return Button ? Button->GetStyle().NormalForeground.GetSpecifiedColor() : FLinearColor::Transparent;
	}
}

// A Widget Blueprint built from kit classes in the designer's way compiles clean and, instanced, is a
// kit window like a native one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDesignerProofTest,
	"Mattekar.UI.Kit.DesignerProof",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDesignerProofTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitDesignerProofTests;
	UClass* WidgetBlueprintClass = FindObject<UClass>(nullptr, TEXT("/Script/UMGEditor.WidgetBlueprint"));
	if (!TestNotNull(TEXT("the editor has the Widget Blueprint class"), WidgetBlueprintClass))
	{
		return false;
	}

	// 1. A transient Widget Blueprint on the panel base mods derive from; never registered or saved.
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/Mattekar/KitDesignerProof_%s"),
		*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	Package->SetFlags(RF_Transient);
	UBaseWidgetBlueprint* Blueprint = Cast<UBaseWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
		UAcHudPanel::StaticClass(), Package, TEXT("WBP_KitDesignerProof"), BPTYPE_Normal, WidgetBlueprintClass,
		UWidgetBlueprintGeneratedClass::StaticClass(), TEXT("AcUiKitDesignerProofTests")));
	if (!TestNotNull(TEXT("a Widget Blueprint on UAcHudPanel is created"), Blueprint))
	{
		Package->MarkAsGarbage();
		return false;
	}
	ON_SCOPE_EXIT
	{
		FBlueprintEditorUtils::RemoveGeneratedClasses(Blueprint);
		Blueprint->ClearFlags(RF_Public | RF_Standalone);
		Blueprint->MarkAsGarbage();
		Package->ClearFlags(RF_Public | RF_Standalone);
		Package->MarkAsGarbage();
	};

	// 2. The designer's tree, and the window's id as a class default (Class Defaults, before compile).
	if (!TestNotNull(TEXT("the Blueprint has a widget tree"), Blueprint->WidgetTree.Get()) ||
		!BuildDesignerTree(*this, *Blueprint->WidgetTree))
	{
		return false;
	}
	if (UObject* ClassDefault = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr)
	{
		SetDesignerProperty(*this, *ClassDefault, TEXT("HudPanelId"), TEXT("FName"), FName(TEXT("KitDesignerProof")));
	}

	// 3. Compile with zero errors.
	FCompilerResultsLog Results;
	Results.bSilentMode = true;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection, &Results);
	for (const TSharedRef<FTokenizedMessage>& Message : Results.Messages)
	{
		AddInfo(FString::Printf(TEXT("compiler: %s"), *Message->ToText().ToString()));
	}
	TestEqual(TEXT("the Blueprint compiles with no errors"), Results.NumErrors, 0);
	TestTrue(TEXT("and is not in the error state"), Blueprint->Status != BS_Error);
	UClass* GeneratedClass = Blueprint->GeneratedClass;
	if (!TestTrue(TEXT("its class is a HUD panel"), GeneratedClass && GeneratedClass->IsChildOf(UAcHudPanel::StaticClass())))
	{
		return false;
	}

	// 4. Instance it and present it as a mod's framed window.
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcHudPanel* Panel = CreateWidget<UAcHudPanel>(Viewport.World, GeneratedClass);
	if (!TestNotNull(TEXT("the Blueprint class instances"), Panel))
	{
		return false;
	}
	ON_SCOPE_EXIT { Panel->RemoveFromParent(); };
	TestEqual(TEXT("the class default id reaches the instance"), Panel->GetHudPanelId(), FName(TEXT("KitDesignerProof")));
	TestTrue(TEXT("the window is presented"), WindowManager->Present(Panel, EAcUiPresentSource::ModExtension));
	const UWidgetTree& Tree = *Panel->WidgetTree;
	UAcUiWindowFrame* Frame = Panel->GetWindowFrame();
	if (!TestTrue(TEXT("the panel adopts the designer's frame"), Frame && Frame == Tree.FindWidget(TEXT("KitProofFrame"))))
	{
		return false;
	}
	// The instance keeps the designer's hierarchy, so the frame and its body are what paints.
	const UWidget* Body = Tree.FindWidget(TEXT("KitProofBody"));
	TestTrue(TEXT("the frame sits under the canvas root"), Tree.RootWidget == Tree.FindWidget(TEXT("KitProofRoot")) &&
		Frame->GetParent() == Tree.RootWidget);
	TestTrue(TEXT("the body is the frame's content"), Body && Frame->GetContent() == Body);
	for (const TCHAR* Child : {TEXT("KitProofSearch"), TEXT("KitProofRow"), TEXT("KitProofCheck"), TEXT("KitProofQuantity")})
	{
		const UWidget* Widget = Tree.FindWidget(Child);
		TestTrue(FString::Printf(TEXT("%s sits in the body"), Child), Widget && Body && Widget->GetParent() == Body);
	}
	for (const TCHAR* Injected : {TEXT("HudLayoutOverlay"), TEXT("HudDragHandle"), TEXT("HudResizeHandle")})
	{
		TestNull(FString::Printf(TEXT("a framed Blueprint panel has no injected %s"), Injected), Tree.FindWidget(Injected));
	}
	TestTrue(TEXT("a framed window is always movable"), Panel->GetHudPanelDiagnostics().bAlwaysMovable);
	TestEqual(TEXT("it stacks as a window"), WindowManager->GetStackIndex(Panel), 0);
	TestEqual(TEXT("the frame shows the designer's title"), Frame->GetTitle().ToString(), FString(TEXT("Proof")));
	TestEqual(TEXT("and the tabs set on its instanced tab strip"), Frame->GetTabStrip()->GetTabCount(), 2);

	// The named slots hold this instance's widgets, not the class's templates.
	UAcUiButton* Settings = Cast<UAcUiButton>(Tree.FindWidget(TEXT("KitProofSettings")));
	UAcUiButton* Clear = Cast<UAcUiButton>(Tree.FindWidget(TEXT("KitProofClear")));
	if (!TestTrue(TEXT("the slotted buttons are in the instance's tree"), Settings && Clear))
	{
		return false;
	}
	TestTrue(TEXT("HeaderActions holds the instance's settings button"), Frame->GetHeaderActions() == Settings);
	TestTrue(TEXT("FooterActions holds the instance's Clear button"), Frame->GetFooterActions() == Clear);
	// N2: a widget marked as a variable is a property of the generated class, bound on the instance.
	const FObjectProperty* SettingsVariable = FindFProperty<FObjectProperty>(GeneratedClass, TEXT("KitProofSettings"));
	TestTrue(TEXT("the settings button is a Blueprint variable bound to the instance's widget"),
		SettingsVariable && SettingsVariable->GetObjectPropertyValue_InContainer(Panel) == Settings);
	// N3: a designer label goes through the label fit (#2079), as SetLabel's does.
	const UAcUiLabelFit* Fit = Cast<UAcUiLabelFit>(Clear->GetContent());
	TestTrue(TEXT("the Clear button's content is the label fit holding its label"),
		Fit && Clear->GetLabelText() && Fit->GetContent() == Clear->GetLabelText());
	TestEqual(TEXT("which shows the designer's label"),
		Clear->GetLabelText() ? Clear->GetLabelText()->GetText().ToString() : FString(), FString(TEXT("Clear")));

	// Interface audio binds every button the kit walk reaches, the frame's own and the stepper's too.
	UAcAudioDomain* Audio = NewObject<UAcAudioDomain>(GetTransientPackage());
	Audio->BindInterfaceControls(Panel);
	const FName PressHandler(TEXT("HandleInterfaceButtonPressed"));
	TSet<FString> BoundNames;
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(Tree, [&](UWidget& Widget, const FString& Name)
	{
		if (const UButton* Button = Cast<UButton>(&Widget))
		{
			if (TestTrue(FString::Printf(TEXT("interface audio binds %s"), *Name),
				Button->OnPressed.Contains(Audio, PressHandler)))
			{
				BoundNames.Add(Name);
			}
		}
	});
	for (const TCHAR* Expected : {TEXT("WindowClose"), TEXT("Tab0"), TEXT("Tab1"), TEXT("KitProofSettings"),
		TEXT("KitProofClear"), TEXT("KitProofRow"), TEXT("KitProofQuantity/Decrease"), TEXT("KitProofQuantity/Increase")})
	{
		TestTrue(FString::Printf(TEXT("the walk reaches and binds %s"), Expected), BoundNames.Contains(Expected));
	}

	// Tooling (ac_ui) reaches each control by its designer name.
	for (const TCHAR* Name : {TEXT("KitProofSettings"), TEXT("KitProofClear"), TEXT("KitProofSearch"),
		TEXT("KitProofRow"), TEXT("KitProofCheck"), TEXT("WindowClose"), TEXT("Tab1"), TEXT("KitProofQuantity/Decrease"),
		TEXT("KitProofQuantity/Value"), TEXT("KitProofQuantity/Increase")})
	{
		TestNotNull(FString::Printf(TEXT("tooling resolves %s"), Name), AcUiKitChrome::Resolve(Tree, Frame, Name));
	}
	TestNull(TEXT("and nothing under a missing name"), AcUiKitChrome::Resolve(Tree, Frame, TEXT("KitProofQuantity/Nothing")));

	// Both contrasts paint from the kit's resolvers: the instanced widgets registered for repaint.
	UAcUiStepper* Quantity = Cast<UAcUiStepper>(Tree.FindWidget(TEXT("KitProofQuantity")));
	UAcUiCheckBox* Check = Cast<UAcUiCheckBox>(Tree.FindWidget(TEXT("KitProofCheck")));
	UAcUiTextField* Search = Cast<UAcUiTextField>(Tree.FindWidget(TEXT("KitProofSearch")));
	UAcUiListRow* Row = Cast<UAcUiListRow>(Tree.FindWidget(TEXT("KitProofRow")));
	if (!TestTrue(TEXT("the body's controls are in the instance's tree"), Quantity && Check && Search && Row))
	{
		return false;
	}
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	FLinearColor CloseGlyph[2];
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		CloseGlyph[bHighContrast ? 1 : 0] = RestLabel(Frame->GetCloseButton());
		TestEqual(FString::Printf(TEXT("%s: the close glyph"), Variant), RestLabel(Frame->GetCloseButton()),
			UAcUiWindowFrame::ResolvePaint(bHighContrast).CloseGlyph);
		TestEqual(FString::Printf(TEXT("%s: the Icon-role settings button"), Variant), RestLabel(Settings),
			AcUiKitStyle::ResolveButton(EAcUiButtonRole::Icon, bHighContrast).Label);
		TestEqual(FString::Printf(TEXT("%s: the Secondary Clear button"), Variant), RestLabel(Clear),
			AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, bHighContrast).Label);
		TestEqual(FString::Printf(TEXT("%s: the stepper's increase button"), Variant),
			RestLabel(Quantity->GetIncreaseButton()),
			AcUiKitStyle::ResolveButton(EAcUiButtonRole::Compact, bHighContrast).Label);
		TestEqual(FString::Printf(TEXT("%s: the check box's box"), Variant),
			Check->GetWidgetStyle().BackgroundImage.TintColor.GetSpecifiedColor(),
			AcUiKitStyle::ResolveCheckBox(bHighContrast).BoxFill);
		TestEqual(FString::Printf(TEXT("%s: the search field's well"), Variant),
			Search->GetWidgetStyle().BackgroundImageNormal.TintColor.GetSpecifiedColor(),
			AcUiKitStyle::ResolveTextField(bHighContrast).Fill);
		TestEqual(FString::Printf(TEXT("%s: the list row's plate"), Variant),
			Row->GetStyle().Normal.TintColor.GetSpecifiedColor(), AcUiKitStyle::ResolveListRow(false, bHighContrast).Fill);
	}
	TestFalse(TEXT("the close glyph repaints between the variants"), CloseGlyph[0].Equals(CloseGlyph[1], 0.001f));
	AcUiPresentation::SetHighContrastOverride(PriorOverride);

	// Conformance holds a designer-built window to the native windows' rules.
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::Check(*Panel, Findings);
	TestEqual(TEXT("the kit conformance check finds nothing"), Findings.Num(), 0);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("conformance: %s@%s"), *Finding.Rule.ToString(), *Finding.Widget));
	}

	// The palette: every public kit widget class the designer can list sits under Mattekar.
	TSet<const UClass*> KitClasses;
	for (UClass* Class : FindPaletteKitClasses())
	{
		KitClasses.Add(Class);
		TestEqual(FString::Printf(TEXT("%s is in the Mattekar palette category"), *Class->GetName()),
			Class->GetDefaultObject<UWidget>()->GetPaletteCategory().ToString(), FString(TEXT("Mattekar")));
	}
	TestTrue(FString::Printf(TEXT("the public kit widget classes are found (%d)"), KitClasses.Num()), KitClasses.Num() >= 18);
	for (const UClass* Used : {UAcUiWindowFrame::StaticClass(), UAcUiButton::StaticClass(), UAcUiTextField::StaticClass(),
		UAcUiListRow::StaticClass(), UAcUiCheckBox::StaticClass(), UAcUiStepper::StaticClass()})
	{
		TestTrue(FString::Printf(TEXT("%s is among them"), *Used->GetName()), KitClasses.Contains(Used));
	}

	// Last: the frame's close closes the window through the window manager (a mod window collapses).
	Frame->GetCloseButton()->OnClicked.Broadcast();
	TestFalse(TEXT("the frame's close collapses the window"), Panel->IsVisible());
	TestEqual(TEXT("and it leaves the stack"), WindowManager->GetStackIndex(Panel), INDEX_NONE);
	return true;
}

// ADR 0046 P3-31: the kit left Experimental. Every public kit widget class the palette can list is
// neither Experimental nor Early Access (so the designer's palette shows it without the Experimental
// badge) and sits under Mattekar, except the classes the ADR's Kit exit keeps Experimental, which must
// still report so: the keep set cannot go stale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitNotExperimentalTest,
	"Mattekar.UI.Kit.NotExperimental",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitNotExperimentalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitDesignerProofTests;
	// ADR 0046 Kit exit: the colour wheel has one consumer (Chat Settings); the context menu's items,
	// opening and choice are C++ only; the slider has one consumer (Settings, #2397); the level frame's are the target
	// frame and the world tooltip; the level column's is the Map's dungeon view (ADR 0058). Each leaves Experimental in
	// its own PR.
	const TSet<const UClass*> KeptExperimental{UAcUiColorWheel::StaticClass(), UAcUiContextMenu::StaticClass(),
		UAcUiSlider::StaticClass(), UAcUiLevelFrame::StaticClass(), UAcUiLevelColumn::StaticClass()};
	const TArray<UClass*> KitClasses = FindPaletteKitClasses();
	TestTrue(FString::Printf(TEXT("the public kit widget classes are found (%d)"), KitClasses.Num()),
		KitClasses.Num() >= 19);
	int32 KeptFound = 0;
	for (UClass* Class : KitClasses)
	{
		bool bIsExperimental = false;
		bool bIsEarlyAccess = false;
		FString MostDerivedClassName;
		FObjectEditorUtils::GetClassDevelopmentStatus(Class, bIsExperimental, bIsEarlyAccess, MostDerivedClassName);
		const bool bKept = KeptExperimental.Contains(Class);
		KeptFound += bKept ? 1 : 0;
		const TCHAR* Expected = bKept ? TEXT("still Experimental") : TEXT("not Experimental");
		TestEqual(FString::Printf(TEXT("%s is %s"), *Class->GetName(), Expected), bIsExperimental, bKept);
		TestFalse(FString::Printf(TEXT("%s is not Early Access"), *Class->GetName()), bIsEarlyAccess);
		TestEqual(FString::Printf(TEXT("%s is in the Mattekar palette category"), *Class->GetName()),
			Class->GetDefaultObject<UWidget>()->GetPaletteCategory().ToString(), FString(TEXT("Mattekar")));
	}
	TestEqual(TEXT("every kept-Experimental class is a public kit class"), KeptFound, KeptExperimental.Num());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

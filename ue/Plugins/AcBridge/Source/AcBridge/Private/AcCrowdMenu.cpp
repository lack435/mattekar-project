// AcCrowdMenu.cpp -- in-editor tuning panel for how creatures move and animate (#7283).
//
// Console command `ac.CrowdMenu` toggles a floating Slate window listing every `ac.Crowd.<Group>.<Name>` console
// variable, grouped by its <Group>, plus the character pose-rate and LOD cvars that predate the prefix. A tunable
// joins the panel by being registered under the prefix: no table here names it. Each row shows the cvar's name,
// the first sentence of its help, its live value (a slider for a number, a box for a bool) and, once changed, its
// default and a reset. Each group resets as one, and "Copy changed" puts every changed value on the clipboard as a
// console line ("ac.Crowd.Split.FadeMs 100 ; default 150"), the format ac.LightingMenu's presets use
// (AcLightingPresets), so the lines paste back into the console.

#include "AcCrowdMenu.h"
#include "AcLightingPresets.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/AutomationTest.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcCrowdMenu, Log, All);

static const TCHAR* const CrowdPrefix = TEXT("ac.Crowd.");

/** The groups in the order a tuner works through them, with their titles; an unknown group follows, by name. */
static const TPair<const TCHAR*, const TCHAR*> CrowdGroupTitles[] = {
	{TEXT("ServerPath"), TEXT("Server path: where a creature is drawn")},
	{TEXT("Locomotion"), TEXT("Legs: which walk, run or stop cycle plays")},
	{TEXT("Split"), TEXT("Upper/lower split: attacks on the move")},
	{TEXT("Separation"), TEXT("Creature separation: crowding")},
	{TEXT("Smoother"), TEXT("Smooth creature movement")},
	{TEXT("Pose"), TEXT("Pose rate and LOD")},
};

/** Cvars from before the prefix that belong with these, and the group they join. */
static const TPair<const TCHAR*, const TCHAR*> CrowdExtraCvars[] = {
	{TEXT("ac.CharacterPoseRate"), TEXT("Pose")},
	{TEXT("ac.CreaturePilot.PoseRate"), TEXT("Pose")},
	{TEXT("ac.CharacterLod.DistanceScale"), TEXT("Pose")},
	{TEXT("ac.CharacterLod.FloorScale"), TEXT("Pose")},
	{TEXT("ac.CharacterLod.Force"), TEXT("Pose")},
	{TEXT("ac.CharacterLod.TriangleBudget"), TEXT("Pose")},
};

/** The group of an `ac.Crowd.<Group>.<Name>` cvar, else of a listed older cvar; empty when it is neither. */
static FString CrowdGroupOf(const FString& Name)
{
	if (Name.StartsWith(CrowdPrefix, ESearchCase::IgnoreCase))
	{
		FString Group;
		FString Rest;
		if (Name.RightChop(FCString::Strlen(CrowdPrefix)).Split(TEXT("."), &Group, &Rest) && !Group.IsEmpty() &&
			!Rest.IsEmpty())
		{
			return Group;
		}
		return FString();
	}
	for (const TPair<const TCHAR*, const TCHAR*>& Extra : CrowdExtraCvars)
	{
		if (Name.Equals(Extra.Key, ESearchCase::IgnoreCase))
		{
			return Extra.Value;
		}
	}
	return FString();
}

static constexpr int32 CrowdGroupCount = static_cast<int32>(UE_ARRAY_COUNT(CrowdGroupTitles));

static int32 CrowdGroupOrder(const FString& Group)
{
	for (int32 Index = 0; Index < CrowdGroupCount; ++Index)
	{
		if (Group.Equals(CrowdGroupTitles[Index].Key, ESearchCase::IgnoreCase))
		{
			return Index;
		}
	}
	return CrowdGroupCount;
}

static FString CrowdGroupTitle(const FString& Group)
{
	const int32 Order = CrowdGroupOrder(Group);
	return Order < CrowdGroupCount ? FString(CrowdGroupTitles[Order].Value) : Group;
}

/** The first sentence of a cvar's help: the panel's one-line description (the tooltip keeps the rest). */
static FString CrowdSummary(const FString& Help)
{
	FString Line = Help;
	int32 Break = INDEX_NONE;
	if (Line.FindChar(TEXT('\n'), Break))
	{
		Line.LeftInline(Break);
	}
	const int32 Stop = Line.Find(TEXT(". "));
	if (Stop != INDEX_NONE)
	{
		Line.LeftInline(Stop + 1);
	}
	return Line.TrimStartAndEnd();
}

/** A slider's drag span and step around a default (typing is not capped, and dragging past an end widens it). */
struct FCrowdSpan
{
	float Min = 0.0f;
	float Max = 1.0f;
	float Delta = 0.01f;
};

static FCrowdSpan CrowdSpanFor(float Default, bool bInteger)
{
	FCrowdSpan Span;
	const float Magnitude = FMath::Abs(Default);
	if (Magnitude > 0.0f)
	{
		Span.Max = Default > 0.0f ? Default * 3.0f : 0.0f;
		Span.Min = Default < 0.0f ? Default * 3.0f : 0.0f;
		Span.Delta = Magnitude / 50.0f;
	}
	if (bInteger)
	{
		Span.Max = FMath::Max(Span.Max, 4.0f);
		Span.Delta = 1.0f;
	}
	return Span;
}

namespace
{
struct FCrowdRow
{
	FString Name;
	IConsoleVariable* Variable = nullptr;
};

struct FCrowdGroup
{
	FString Key;
	TArray<FCrowdRow> Rows;
};

// One window, torn down with the Slate window itself.
class FAcCrowdMenu
{
public:
	static FAcCrowdMenu& Get()
	{
		static FAcCrowdMenu Instance;
		return Instance;
	}

	void Toggle()
	{
		if (Window.IsValid())
		{
			Window.Pin()->RequestDestroyWindow();
			return;
		}
		Open();
	}

	// The window's widgets and the ticker call back into this module's code, so the module tears them down
	// before it unloads: the closed callback is dropped first, then the window goes at once, not next frame.
	void Shutdown()
	{
		if (TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
			TickerHandle.Reset();
		}
		if (const TSharedPtr<SWindow> OpenWindow = Window.Pin())
		{
			OpenWindow->SetOnWindowClosed(FOnWindowClosed());
			if (FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().DestroyWindowImmediately(OpenWindow.ToSharedRef());
			}
		}
		Window.Reset();
		Groups.Reset();
	}

private:
	TWeakPtr<SWindow> Window;
	FTSTicker::FDelegateHandle TickerHandle;
	TArray<FCrowdGroup> Groups;
	TArray<FString> Names;
	AcLightingPresets::FBaselines Baselines;
	FString Filter;
	bool bChangedOnly = false;
	FString Status;

	void Gather()
	{
		Groups.Reset();
		Names.Reset();
		TMap<FString, int32> GroupIndex;
		const auto Add = [this, &GroupIndex](const FString& Name, IConsoleVariable* Variable)
		{
			const FString Group = CrowdGroupOf(Name);
			if (Group.IsEmpty() || !Variable)
			{
				return;
			}
			int32* Index = GroupIndex.Find(Group);
			if (!Index)
			{
				Index = &GroupIndex.Add(Group, Groups.Num());
				Groups.Add({Group, {}});
			}
			Groups[*Index].Rows.Add({Name, Variable});
		};
		IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda(
			[&Add](const TCHAR* Name, IConsoleObject* Object)
			{
				Add(Name, Object ? Object->AsVariable() : nullptr);
			}), CrowdPrefix);
		for (const TPair<const TCHAR*, const TCHAR*>& Extra : CrowdExtraCvars)
		{
			Add(Extra.Key, IConsoleManager::Get().FindConsoleVariable(Extra.Key));
		}
		Groups.Sort([](const FCrowdGroup& A, const FCrowdGroup& B)
		{
			const int32 OrderA = CrowdGroupOrder(A.Key);
			const int32 OrderB = CrowdGroupOrder(B.Key);
			return OrderA != OrderB ? OrderA < OrderB : A.Key < B.Key;
		});
		for (FCrowdGroup& Group : Groups)
		{
			for (const FCrowdRow& Row : Group.Rows)
			{
				Names.Add(Row.Name);
			}
		}
	}

	bool IsRowShown(const FCrowdRow& Row) const
	{
		return (Filter.IsEmpty() || Row.Name.Contains(Filter, ESearchCase::IgnoreCase)) &&
			(!bChangedOnly || AcLightingPresets::IsChanged(*Row.Variable));
	}

	TSharedRef<SWidget> Control(IConsoleVariable* Variable)
	{
		if (Variable->IsVariableBool())
		{
			return SNew(SCheckBox)
				.IsChecked_Lambda([Variable]() { return Variable->GetBool() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Variable](ECheckBoxState State)
				{
					Variable->Set(State == ECheckBoxState::Checked, ECVF_SetByConsole);
				});
		}
		const bool bInteger = Variable->IsVariableInt();
		const FCrowdSpan Span = CrowdSpanFor(FCString::Atof(*Variable->GetDefaultValue()), bInteger);
		return SNew(SSpinBox<float>)
			.MinSliderValue(Span.Min).MaxSliderValue(Span.Max)
			.SupportDynamicSliderMaxValue(true)
			.SupportDynamicSliderMinValue(true)
			.Delta(Span.Delta)
			.Value_Lambda([Variable]() { return Variable->GetFloat(); })
			.OnValueChanged_Lambda([Variable, bInteger](float Value)
			{
				if (bInteger)
				{
					Variable->Set(FMath::RoundToInt32(Value), ECVF_SetByConsole);
				}
				else
				{
					Variable->Set(Value, ECVF_SetByConsole);
				}
			});
	}

	// The cvar's name (bold, with its default, once changed), its one-line description, its live control, and a
	// reset to what set it before the console.
	TSharedRef<SWidget> Row(const FCrowdRow& Entry)
	{
		IConsoleVariable* Variable = Entry.Variable;
		const FString Name = Entry.Name;
		const FString Help = Variable->GetHelp();
		const FCrowdRow Copy = Entry;
		return SNew(SVerticalBox)
			.Visibility_Lambda([this, Copy]() { return IsRowShown(Copy) ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.6f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
						.Text_Lambda([this, Name, Variable]()
						{
							return FText::FromString(AcLightingPresets::IsChanged(*Variable)
								? FString::Printf(TEXT("%s (default %s)"), *Name, *Baselines.Get(Name)) : Name);
						})
						.ToolTipText(FText::FromString(Help))
						.Font_Lambda([Variable]()
						{
							return FCoreStyle::GetDefaultFontStyle(AcLightingPresets::IsChanged(*Variable) ? "Bold" : "Regular", 9);
						})
				]
				+ SHorizontalBox::Slot().FillWidth(0.4f).Padding(4.0f, 1.0f).VAlign(VAlign_Center)
				[
					Control(Variable)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SButton)
						.Text(FText::FromString(TEXT("Reset")))
						.ToolTipText_Lambda([this, Name]() { return FText::FromString(TEXT("Back to ") + Baselines.Get(Name)); })
						.Visibility_Lambda([Variable]()
						{
							return AcLightingPresets::IsChanged(*Variable) ? EVisibility::Visible : EVisibility::Hidden;
						})
						.OnClicked_Lambda([Variable]()
						{
							AcLightingPresets::Reset(*Variable);
							return FReply::Handled();
						})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(8.0f, 0.0f, 0.0f, 3.0f)
			[
				SNew(STextBlock)
					.AutoWrapText(true)
					.Text(FText::FromString(CrowdSummary(Help)))
					.ToolTipText(FText::FromString(Help))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
			];
	}

	TSharedRef<SWidget> Section(const FCrowdGroup& Group)
	{
		TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
		TArray<FString> GroupNames;
		for (const FCrowdRow& Entry : Group.Rows)
		{
			Rows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)[Row(Entry)];
			GroupNames.Add(Entry.Name);
		}
		Rows->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0.0f, 2.0f)
		[
			SNew(SButton)
				.Text(FText::FromString(TEXT("Reset group")))
				.OnClicked_Lambda([this, GroupNames]()
				{
					Status = FString::Printf(TEXT("Reset %d value(s)."), AcLightingPresets::ResetAll(GroupNames, true));
					return FReply::Handled();
				})
		];
		const FString Title = CrowdGroupTitle(Group.Key);
		const TArray<FCrowdRow> Entries = Group.Rows;
		return SNew(SExpandableArea)
			.AreaTitle_Lambda([Title, Entries]()
			{
				int32 Changed = 0;
				for (const FCrowdRow& Entry : Entries)
				{
					Changed += AcLightingPresets::IsChanged(*Entry.Variable) ? 1 : 0;
				}
				return FText::FromString(Changed > 0 ? FString::Printf(TEXT("%s (%d changed)"), *Title, Changed) : Title);
			})
			.AreaTitleFont(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.Visibility_Lambda([this, Entries]()
			{
				for (const FCrowdRow& Entry : Entries)
				{
					if (IsRowShown(Entry))
					{
						return EVisibility::Visible;
					}
				}
				return EVisibility::Collapsed;
			})
			.BodyContent()[Rows];
	}

	TSharedRef<SWidget> Toolbar()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SSearchBox)
						.HintText(FText::FromString(TEXT("Filter by name")))
						.OnTextChanged_Lambda([this](const FText& Text) { Filter = Text.ToString().TrimStartAndEnd(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.0f, 0.0f).VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
						.IsChecked_Lambda([this]() { return bChangedOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bChangedOnly = State == ECheckBoxState::Checked; })
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("Changed only")))
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f, 0.0f)
				[
					SNew(SButton).HAlign(HAlign_Center)
						.Text(FText::FromString(TEXT("Copy changed")))
						.ToolTipText(FText::FromString(TEXT("Put every changed value on the clipboard as a console line")))
						.OnClicked_Lambda([this]()
						{
							const FString Text = AcLightingPresets::Format(Names, Baselines, true);
							FPlatformApplicationMisc::ClipboardCopy(*Text);
							int32 Lines = 0;
							for (const TCHAR Character : Text)
							{
								Lines += Character == TEXT('\n') ? 1 : 0;
							}
							Status = FString::Printf(TEXT("Copied %d changed value(s)."), Lines);
							return FReply::Handled();
						})
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f, 0.0f)
				[
					SNew(SButton).HAlign(HAlign_Center)
						.Text(FText::FromString(TEXT("Reset all")))
						.OnClicked_Lambda([this]()
						{
							Status = FString::Printf(TEXT("Reset %d value(s)."), AcLightingPresets::ResetAll(Names, true));
							return FReply::Handled();
						})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
					.Text_Lambda([this]() { return FText::FromString(Status); })
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
			];
	}

	bool Tick(float DeltaTime)
	{
		if (!Window.IsValid())
		{
			return false;
		}
		// A value no console set is what a reset returns to.
		Baselines.Observe(Names);
		return true;
	}

	void OnClosed(const TSharedRef<SWindow>& Closed)
	{
		if (TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
			TickerHandle.Reset();
		}
		Window.Reset();
	}

	void Open()
	{
		if (!FSlateApplication::IsInitialized())
		{
			UE_LOG(LogAcCrowdMenu, Warning, TEXT("Slate not initialized -- cannot open the crowd menu"));
			return;
		}
		Gather();
		Baselines.Observe(Names);
		Status = FString::Printf(TEXT("%d value(s); every change applies at once."), Names.Num());
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		for (const FCrowdGroup& Group : Groups)
		{
			Content->AddSlot().AutoHeight().Padding(6.0f, 4.0f, 6.0f, 0.0f)[Section(Group)];
		}
		TSharedRef<SWindow> NewWindow = SNew(SWindow)
			.Title(FText::FromString(TEXT("Mattekar Crowd Tuning")))
			.ClientSize(FVector2D(620.0f, 900.0f))
			.SupportsMaximize(false)
			.SupportsMinimize(true)
			[
				SNew(SBorder)
					.Padding(4.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(6.0f, 2.0f)
					[
						Toolbar()
					]
					+ SVerticalBox::Slot().FillHeight(1.0f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							Content
						]
					]
				]
			];
		NewWindow->SetOnWindowClosed(FOnWindowClosed::CreateRaw(this, &FAcCrowdMenu::OnClosed));
		FSlateApplication::Get().AddWindow(NewWindow);
		Window = NewWindow;
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAcCrowdMenu::Tick));
	}
};
}

static FAutoConsoleCommand GAcCrowdMenuCommand(
	TEXT("ac.CrowdMenu"),
	TEXT("Toggle the crowd tuning panel: every ac.Crowd.* value for how creatures move and animate, with the pose-rate ")
	TEXT("and LOD cvars, each live, with resets and a copy of the changed ones as console lines."),
	FConsoleCommandDelegate::CreateLambda([]() { FAcCrowdMenu::Get().Toggle(); }));

void AcCrowdMenu::Shutdown()
{
	FAcCrowdMenu::Get().Shutdown();
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCrowdMenuGroupingTest, "Mattekar.Tools.CrowdMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCrowdMenuGroupingTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("A prefixed cvar joins its group"), CrowdGroupOf(TEXT("ac.Crowd.ServerPath.BufferMs")),
		FString(TEXT("ServerPath")));
	TestTrue(TEXT("The prefix alone, or a group with no name, joins nothing"),
		CrowdGroupOf(TEXT("ac.Crowd.Split")).IsEmpty() && CrowdGroupOf(TEXT("ac.Crowd.Split.")).IsEmpty());
	TestEqual(TEXT("A listed older cvar joins its group"), CrowdGroupOf(TEXT("ac.CreaturePilot.PoseRate")),
		FString(TEXT("Pose")));
	TestTrue(TEXT("Anything else joins nothing"), CrowdGroupOf(TEXT("ac.ExposureEV")).IsEmpty());
	TestTrue(TEXT("Known groups keep their order; an unknown one follows"),
		CrowdGroupOrder(TEXT("ServerPath")) < CrowdGroupOrder(TEXT("Split")) &&
		CrowdGroupOrder(TEXT("Pose")) < CrowdGroupOrder(TEXT("Zebra")));
	TestEqual(TEXT("The description is the help's first sentence"),
		CrowdSummary(TEXT("Drawn this far behind (ms). Longer smooths more.\nMore.")), FString(TEXT("Drawn this far behind (ms).")));
	const FCrowdSpan Positive = CrowdSpanFor(0.15f, false);
	TestTrue(TEXT("A positive default drags from 0 to three times it"),
		Positive.Min == 0.0f && FMath::IsNearlyEqual(Positive.Max, 0.45f, 1.0e-4f) && Positive.Delta > 0.0f);
	const FCrowdSpan Zero = CrowdSpanFor(0.0f, false);
	TestTrue(TEXT("A zero default drags over 0 to 1"), Zero.Min == 0.0f && Zero.Max == 1.0f);
	const FCrowdSpan Integer = CrowdSpanFor(1.0f, true);
	TestTrue(TEXT("An integer steps by one"), Integer.Delta == 1.0f && Integer.Max >= 4.0f);
	return true;
}

#endif

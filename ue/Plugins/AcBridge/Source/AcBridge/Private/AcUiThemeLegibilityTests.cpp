#include "AcUiTheme.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcTextStyle.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"

#include "Components/Button.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace
{
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::DeltaE;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
	using AcUiContrastTest::VariantName;

	/**
	 * The lowest alpha a window draws its inset ground at under selectable rows (Magic,
	 * Journal, Social, Inventory: 0.96), the thinnest margin a row's outline and plate have.
	 */
	constexpr float LegibilityTestRowGroundAlpha = 0.96f;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeLegibilityTest,
	"Mattekar.UI.Theme.Legibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeLegibilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The shipped theme's rules (ADR 0046 P2 Ink Codex), in both variants, against the worst
	// case: the translucent panel over pure white (a HUD window over snow in daylight).
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::LoadFromDisk();
	const TCHAR* const TextRoles[] = {
		TEXT("color.accent"), TEXT("color.accentStrong"), TEXT("color.text"), TEXT("color.textMuted"),
		TEXT("color.lore"), TEXT("color.warning"), TEXT("color.positive"), TEXT("color.negative"),
		TEXT("color.info"),
	};
	// Plates that carry body text (labels, rows, tabs), each over the panel.
	const TCHAR* const TextPlates[] = {
		TEXT("color.panelInset"), TEXT("color.panelRaised"), TEXT("color.panelDanger"),
		TEXT("color.panelPositive"), TEXT("color.accentPlate"), TEXT("color.selection"),
		TEXT("button.fill"), TEXT("button.primaryFill"), TEXT("button.compactFill"),
		TEXT("button.destructiveFill"), TEXT("button.tabFill"), TEXT("button.tabSelectedFill"),
		TEXT("button.rowFill"), TEXT("button.rowSelectedFill"),
	};
	// Non-text indicators and the colour on each side of them (nullptr: the panel itself).
	const TPair<const TCHAR*, const TCHAR*> Indicators[] = {
		{TEXT("color.selectionEdge"), nullptr}, {TEXT("color.selectionEdge"), TEXT("color.selection")},
		{TEXT("button.edge"), nullptr}, {TEXT("button.edge"), TEXT("button.fill")},
		{TEXT("button.destructiveEdge"), nullptr}, {TEXT("button.destructiveEdge"), TEXT("button.destructiveFill")},
		// A toggled glyph button (UAcUiButton::SetToggled): its horn edge (accentStrong under the pointer)
		// against its accentPlate fill, and a muted mark drawn on that plate (the Map's Follow crosshair). The
		// accent pair is also a lit image glyph on that plate (UAcUiButton::SetImageLabel, the menu bar's, #2247).
		{TEXT("color.accent"), TEXT("color.accentPlate")}, {TEXT("color.accentStrong"), TEXT("color.accentPlate")},
		{TEXT("color.textMuted"), TEXT("color.accentPlate")},
	};
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = VariantName(bHighContrast);
		auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));
		double Lowest = 21.0;
		for (const TCHAR* Role : TextRoles)
		{
			const double Ratio = Contrast(Over(Panel, Get(Role)), Panel);
			Lowest = FMath::Min(Lowest, Ratio);
			TestTrue(FString::Printf(TEXT("%s %s on the panel over white is %.2f:1 (needs 4.5)"), Role, Variant,
				Ratio), Ratio >= 4.5);
		}
		for (const TCHAR* PlateToken : TextPlates)
		{
			const FSrgb Plate = Over(Panel, Get(PlateToken));
			const double Ratio = Contrast(Over(Plate, Get(TEXT("color.text"))), Plate);
			Lowest = FMath::Min(Lowest, Ratio);
			TestTrue(FString::Printf(TEXT("color.text %s on %s is %.2f:1 (needs 4.5)"), Variant, PlateToken, Ratio),
				Ratio >= 4.5);
		}
		double LowestIndicator = 21.0;
		for (const TPair<const TCHAR*, const TCHAR*>& Indicator : Indicators)
		{
			const FSrgb Beside = Indicator.Value == nullptr ? Panel : Over(Panel, Get(Indicator.Value));
			const double Ratio = Contrast(Over(Beside, Get(Indicator.Key)), Beside);
			LowestIndicator = FMath::Min(LowestIndicator, Ratio);
			TestTrue(FString::Printf(TEXT("%s %s beside %s is %.2f:1 (needs 3)"), Indicator.Key, Variant,
				Indicator.Value == nullptr ? TEXT("color.panel") : Indicator.Value, Ratio), Ratio >= 3.0);
		}
		AddInfo(FString::Printf(TEXT("%s: lowest text contrast %.2f:1, lowest indicator %.2f:1"), Variant,
			Lowest, LowestIndicator));

		// Text fields (schema version 3): the placeholder reads on the field, and the field's edge
		// shows where it is against the panel (and against its own fill).
		const FSrgb Field = Over(Panel, Get(TEXT("control.fieldFill")));
		const double Placeholder = Contrast(Over(Field, Get(TEXT("control.placeholder"))), Field);
		TestTrue(FString::Printf(TEXT("control.placeholder %s on control.fieldFill is %.2f:1 (needs 4.5)"), Variant,
			Placeholder), Placeholder >= 4.5);
		const double FieldEdge = Contrast(Over(Panel, Get(TEXT("control.fieldEdge"))), Panel);
		TestTrue(FString::Printf(TEXT("control.fieldEdge %s beside color.panel is %.2f:1 (needs 3)"), Variant,
			FieldEdge), FieldEdge >= 3.0);
		const double FieldEdgeOnFill = Contrast(Over(Field, Get(TEXT("control.fieldEdge"))), Field);
		TestTrue(FString::Printf(TEXT("control.fieldEdge %s beside control.fieldFill is %.2f:1 (needs 3)"), Variant,
			FieldEdgeOnFill), FieldEdgeOnFill >= 3.0);
		AddInfo(FString::Printf(TEXT("%s: placeholder %.2f:1 on the field, field edge %.2f:1 beside the panel"),
			Variant, Placeholder, FieldEdge));

		// Vital meters (ADR 0046 P3-10, UAcUiVitalMeter): each vital's fill stands out from the dark
		// track it fills. The meter's edge is control.fieldEdge, whose 3:1 beside the panel is above.
		const FSrgb Track = Over(Panel, Get(TEXT("control.trackFill")));
		for (const TCHAR* Vital : {TEXT("meter.health"), TEXT("meter.stamina"), TEXT("meter.mana")})
		{
			const double Ratio = Contrast(Over(Track, Get(Vital)), Track);
			TestTrue(FString::Printf(TEXT("%s %s on control.trackFill is %.2f:1 (needs 3)"), Vital, Variant, Ratio),
				Ratio >= 3.0);
		}

		// Check boxes (ADR 0046 P3-05, UAcUiCheckBox): the box's horn edge (at the kit's 0.7)
		// shows where it is against the panel and its own well, at rest and lifted under the
		// pointer, and the check mark (control.markEdge) stands out in the well either way.
		for (const TCHAR* Well : {TEXT("control.checkFill"), TEXT("control.checkHoverFill")})
		{
			const FSrgb WellColor = Over(Panel, Get(Well));
			const double Mark = Contrast(Over(WellColor, Get(TEXT("control.markEdge"))), WellColor);
			TestTrue(FString::Printf(TEXT("%s: control.markEdge in %s is %.2f:1 (needs 3)"), Variant, Well, Mark),
				Mark >= 3.0);
		}

		// Vellum pages (schema version 4): ink, muted ink and the link colour read on the page's
		// ground, and its rule shows there; a plated button (the paging arrows, Record) stands out
		// on the page as a button. The page is opaque, so the world behind never shows through.
		const FSrgb Ground = Over(FSrgb(), Get(TEXT("document.ground")));
		for (const TCHAR* Ink : {TEXT("document.ink"), TEXT("document.inkMuted"), TEXT("document.link")})
		{
			const double Ratio = Contrast(Over(Ground, Get(Ink)), Ground);
			TestTrue(FString::Printf(TEXT("%s %s on document.ground is %.2f:1 (needs 4.5)"), Ink, Variant, Ratio),
				Ratio >= 4.5);
		}
		const double PageRule = Contrast(Over(Ground, Get(TEXT("document.rule"))), Ground);
		TestTrue(FString::Printf(TEXT("document.rule %s on document.ground is %.2f:1 (needs 3)"), Variant, PageRule),
			PageRule >= 3.0);
		for (const TCHAR* Plate : {TEXT("button.fill"), TEXT("button.compactFill"), TEXT("button.destructiveFill")})
		{
			const double Ratio = Contrast(Over(Ground, Get(Plate)), Ground);
			TestTrue(FString::Printf(TEXT("%s %s beside document.ground is %.2f:1 (needs 3)"), Plate, Variant, Ratio),
				Ratio >= 3.0);
		}
		const double PageVsPanel = Contrast(Ground, Panel);
		AddInfo(FString::Printf(TEXT("%s: ink %.2f:1 and rule %.2f:1 on the page, which stands %.2f:1 off the panel"),
			Variant, Contrast(Over(Ground, Get(TEXT("document.ink"))), Ground), PageRule, PageVsPanel));

		// Item slots (schema version 5): a slot's gold ring and a refusal's red one stand out from the
		// keyline inside them, which is what keeps them legible over any art; the count reads on its
		// keyline outline; an empty slot's edge shows where it is beside the panel and its own well.
		const FSrgb Keyline = Over(Panel, Get(TEXT("slot.keyline")));
		for (const TCHAR* Ring : {TEXT("color.selectionEdge"), TEXT("color.negative")})
		{
			const double Ratio = Contrast(Over(Keyline, Get(Ring)), Keyline);
			TestTrue(FString::Printf(TEXT("%s %s beside slot.keyline is %.2f:1 (needs 3)"), Ring, Variant, Ratio), Ratio >= 3.0);
		}
		const double Count = Contrast(Over(Keyline, Get(TEXT("color.text"))), Keyline);
		TestTrue(FString::Printf(TEXT("color.text %s on slot.keyline is %.2f:1 (needs 4.5)"), Variant, Count), Count >= 4.5);
		const FSrgb Well = Over(Panel, Get(TEXT("color.panelInset")));
		const double EdgeOnPanel = Contrast(Over(Panel, Get(TEXT("slot.emptyEdge"))), Panel);
		const double EdgeOnWell = Contrast(Over(Well, Get(TEXT("slot.emptyEdge"))), Well);
		TestTrue(FString::Printf(TEXT("slot.emptyEdge %s is %.2f:1 beside color.panel and %.2f:1 beside color.panelInset "
			"(needs 3)"), Variant, EdgeOnPanel, EdgeOnWell), EdgeOnPanel >= 3.0 && EdgeOnWell >= 3.0);

		// Chat lines (schema version 6): every kind's colour reads at 4.5:1 on the log's ground, the inset
		// drawn at 0.92 over white (AcChatLayout.cpp).
		FLinearColor ChatGroundFill = Get(TEXT("color.panelInset"));
		ChatGroundFill.A = FMath::Min(ChatGroundFill.A, 0.92f);
		const FSrgb ChatGround = Over(FSrgb(), ChatGroundFill);
		int32 ChatTokens = 0;
		double LowestChat = 21.0;
		for (const FName Token : AcUiTheme::GetTokens())
		{
			if (!Token.ToString().StartsWith(TEXT("chat.")))
			{
				continue;
			}
			++ChatTokens;
			const double Ratio = Contrast(Over(ChatGround, Theme->Get(Token, bHighContrast)), ChatGround);
			LowestChat = FMath::Min(LowestChat, Ratio);
			TestTrue(FString::Printf(TEXT("%s %s on the chat log is %.2f:1 (needs 4.5)"), *Token.ToString(), Variant, Ratio),
				Ratio >= 4.5);
		}
		TestEqual(TEXT("every chat line kind has a token"), ChatTokens, 21);
		AddInfo(FString::Printf(TEXT("%s: lowest chat line contrast %.2f:1"), Variant, LowestChat));

		// Selected text in the log (schema version 9): the highlight stands off the log's ground (a cool plate on a
		// warm ground: 1.4:1), and every kind's colour reads on it at 3:1 (it is read for a moment, then copied).
		const FSrgb Highlight = Over(ChatGround, Get(TEXT("color.textHighlight")));
		const double HighlightOnLog = Contrast(Highlight, ChatGround);
		TestTrue(FString::Printf(TEXT("color.textHighlight %s against the chat log is %.2f:1 (needs 1.4)"), Variant, HighlightOnLog),
			HighlightOnLog >= 1.4);
		for (const FName Token : AcUiTheme::GetTokens())
		{
			if (Token.ToString().StartsWith(TEXT("chat.")))
			{
				const double Ratio = Contrast(Over(Highlight, Theme->Get(Token, bHighContrast)), Highlight);
				TestTrue(FString::Printf(TEXT("%s %s on color.textHighlight is %.2f:1 (needs 3)"), *Token.ToString(), Variant, Ratio),
					Ratio >= 3.0);
			}
		}

		// Floating combat numbers by damage type (schema version 7, #2409): each reads at 4.5:1 on its own
		// outline (black at 0.85, AcFloatingCombatTextDomain), the worst case being that outline over white.
		const FSrgb Outline = Over(FSrgb(), FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
		int32 DamageTokens = 0;
		for (const FName Token : AcUiTheme::GetTokens())
		{
			if (!Token.ToString().StartsWith(TEXT("damage.")))
			{
				continue;
			}
			++DamageTokens;
			const double Ratio = Contrast(Over(Outline, Theme->Get(Token, bHighContrast)), Outline);
			TestTrue(FString::Printf(TEXT("%s %s on the number's outline is %.2f:1 (needs 4.5)"), *Token.ToString(),
				Variant, Ratio), Ratio >= 4.5);
		}
		TestEqual(TEXT("eight damage types and the fallback have a token"), DamageTokens, 9);
	}

	// A text field on a vellum page (the kit's paint, from the live theme): typed ink and the
	// placeholder read in its well, its rule edge (and the link edge while it holds the keyboard)
	// shows against the page and the well, and ink reads on the plate behind selected text.
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = VariantName(bHighContrast);
		const AcUiKitStyle::FTextFieldPaint Field = AcUiKitStyle::ResolveTextField(bHighContrast, EAcUiSurface::Vellum);
		const FSrgb Ground = Over(FSrgb(), AcUiTheme::Get().Get(TEXT("document.ground"), bHighContrast));
		const FSrgb Well = Over(Ground, Field.Fill);
		const FSrgb Selected = Over(Well, Field.TextSelection);
		const TPair<const TCHAR*, double> TextPairs[] = {
			{TEXT("typed ink in the well"), Contrast(Over(Well, Field.Text), Well)},
			{TEXT("the placeholder in the well"), Contrast(Over(Well, Field.Placeholder), Well)},
			{TEXT("ink on selected text's plate"), Contrast(Over(Selected, Field.Text), Selected)},
		};
		for (const TPair<const TCHAR*, double>& Pair : TextPairs)
		{
			TestTrue(FString::Printf(TEXT("vellum field %s: %s is %.2f:1 (needs 4.5)"), Variant, Pair.Key, Pair.Value),
				Pair.Value >= 4.5);
		}
		for (const TPair<const TCHAR*, FLinearColor>& Edge : {TPair<const TCHAR*, FLinearColor>(TEXT("rest"), Field.Edge),
			TPair<const TCHAR*, FLinearColor>(TEXT("focused"), Field.FocusEdge)})
		{
			const double OnGround = Contrast(Over(Ground, Edge.Value), Ground);
			const double OnWell = Contrast(Over(Well, Edge.Value), Well);
			TestTrue(FString::Printf(TEXT("vellum field %s: its %s edge is %.2f:1 on the page and %.2f:1 on its well "
				"(needs 3)"), Variant, Edge.Key, OnGround, OnWell), OnGround >= 3.0 && OnWell >= 3.0);
		}
	}

	// High contrast: a plate that marks a state stands out from each ground a window uses
	// (the inset at the alpha row windows draw it, over white). The selection plate stands
	// 2:1, its 3:1 gold edge carrying the rest, so the saturated status colours still read
	// on it; accentPlate has no edge, so the plate alone marks an active toggle at 3:1.
	const TPair<const TCHAR*, double> StatePlates[] = {
		{TEXT("color.selection"), 2.0}, {TEXT("color.accentPlate"), 3.0},
	};
	for (const TPair<const TCHAR*, double>& StatePlate : StatePlates)
	{
		for (const TCHAR* GroundToken : {TEXT("color.panel"), TEXT("color.panelInset")})
		{
			FLinearColor GroundFill = Theme->Get(GroundToken, true);
			if (FCString::Strcmp(GroundToken, TEXT("color.panelInset")) == 0)
			{
				GroundFill.A = FMath::Min(GroundFill.A, LegibilityTestRowGroundAlpha);
			}
			const FSrgb Ground = Over(FSrgb(), GroundFill);
			const double Ratio = Contrast(Over(Ground, Theme->Get(StatePlate.Key, true)), Ground);
			TestTrue(FString::Printf(TEXT("%s highContrast against %s is %.2f:1 (needs %.0f)"), StatePlate.Key,
				GroundToken, Ratio, StatePlate.Value), Ratio >= StatePlate.Value);
		}
	}

	// Emphasis and the selected state are different meanings, so never one colour; and each
	// pair of text colours a player must tell apart (a warning from the gold accent, a debuff
	// from body text) stays at least 15 apart in CIELAB.
	const TPair<const TCHAR*, const TCHAR*> DistinctPairs[] = {
		{TEXT("color.warning"), TEXT("color.accent")}, {TEXT("color.warning"), TEXT("color.accentStrong")},
		{TEXT("color.warning"), TEXT("color.textMuted")}, {TEXT("color.warning"), TEXT("color.negative")},
		{TEXT("color.negative"), TEXT("color.text")}, {TEXT("color.negative"), TEXT("color.textMuted")},
		{TEXT("color.negative"), TEXT("color.accent")}, {TEXT("color.positive"), TEXT("color.info")},
		{TEXT("color.positive"), TEXT("color.textMuted")}, {TEXT("color.info"), TEXT("color.textMuted")},
		// An active spell (Accent) beside a raised stat (positive) and a quiet row (textMuted) in one tooltip.
		{TEXT("color.accent"), TEXT("color.positive")}, {TEXT("color.accent"), TEXT("color.textMuted")},
	};
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = VariantName(bHighContrast);
		TestFalse(FString::Printf(TEXT("%s: accentPlate and selection are different colours"), Variant),
			Theme->Get(TEXT("color.accentPlate"), bHighContrast).Equals(Theme->Get(TEXT("color.selection"), bHighContrast),
				0.001f));
		for (const TPair<const TCHAR*, const TCHAR*>& Pair : DistinctPairs)
		{
			const double Difference = DeltaE(Over(FSrgb(), Theme->Get(Pair.Key, bHighContrast)),
				Over(FSrgb(), Theme->Get(Pair.Value, bHighContrast)));
			TestTrue(FString::Printf(TEXT("%s %s and %s differ by %.1f (needs 15)"), Variant, Pair.Key, Pair.Value,
				Difference), Difference >= 15.0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeSelectedPlateTest,
	"Mattekar.UI.Theme.SelectedPlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeSelectedPlateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The styled widgets read the live theme, so measure it without a session's
	// ac.Ui.PanelOpacity override, and put the player's value back afterwards.
	IConsoleVariable* PanelOpacity = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
	const float PlayerPanelOpacity = PanelOpacity != nullptr ? PanelOpacity->GetFloat() : -1.0f;
	ON_SCOPE_EXIT
	{
		if (PanelOpacity != nullptr)
		{
			PanelOpacity->Set(PlayerPanelOpacity, ECVF_SetByConsole);
		}
	};
	if (PanelOpacity != nullptr)
	{
		PanelOpacity->Set(-1.0f, ECVF_SetByConsole);
	}
	const TSharedRef<const FAcUiResolvedTheme> Original = AcUiTheme::GetShared();
	const FAcUiResolvedTheme& Theme = *Original;
	auto Tint = [](const FSlateBrush& Brush) { return Brush.TintColor.GetSpecifiedColor(); };
	auto Edge = [](const FSlateBrush& Brush) { return Brush.OutlineSettings.Color.GetSpecifiedColor(); };
	// Every text colour a selectable row draws: its name, its secondary line, and a value in
	// any status colour (a buffed or debuffed skill, an acquired augmentation, a link).
	const TCHAR* const RowTextRoles[] = {
		TEXT("color.text"), TEXT("color.textMuted"), TEXT("color.accent"), TEXT("color.accentStrong"),
		TEXT("color.positive"), TEXT("color.negative"), TEXT("color.warning"), TEXT("color.info"),
	};

	// The styled widgets read the contrast in effect (AcUiPresentation), so each variant is styled
	// under the session contrast override, never the player's setting, and the override that was
	// in effect is put back afterwards.
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = VariantName(bHighContrast);
		auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme.Get(Token, bHighContrast); };
		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));

		// A selected plate: the selection fill with a 2 px selection edge (a kit list row's, which
		// every selectable row and list is now drawn with).
		UAcUiListRow* Idle = NewObject<UAcUiListRow>(GetTransientPackage());
		UAcUiListRow* Selected = NewObject<UAcUiListRow>(GetTransientPackage());
		Idle->SetColumns({FAcUiListColumn()});
		Selected->SetColumns({FAcUiListColumn()});
		Selected->SetSelected(true);
		const FButtonStyle& IdleStyle = Idle->GetStyle();
		const FButtonStyle& SelectedStyle = Selected->GetStyle();
		TestEqual(FString::Printf(TEXT("%s: a selected plate is the selection fill"), Variant),
			Tint(SelectedStyle.Normal), Get(TEXT("color.selection")));
		TestEqual(FString::Printf(TEXT("%s: a selected plate is outlined in the selection edge"), Variant),
			Edge(SelectedStyle.Normal), Get(TEXT("color.selectionEdge")));
		TestEqual(FString::Printf(TEXT("%s: an idle plate is the raised panel"), Variant),
			Tint(IdleStyle.Normal), Get(TEXT("color.panelRaised")));
		TestEqual(TEXT("the plate is not tinted again by the background colour"),
			Selected->GetBackgroundColor(), FLinearColor::White);
		TestFalse(FString::Printf(TEXT("%s: a selected row answers the pointer"), Variant),
			Edge(SelectedStyle.Hovered).Equals(Edge(SelectedStyle.Normal), 0.001f)
				&& Tint(SelectedStyle.Hovered).Equals(Tint(SelectedStyle.Normal), 0.001f));

		// Every state a row can show, as styled, on each ground a row sits on: the panel, and
		// the inset ground the row windows draw at LegibilityTestRowGroundAlpha, both over white. Its text
		// reads on the plate. Its outline is a 3:1 indicator against the plate it rims and the
		// ground around it: Slate draws the outline band in the outline colour itself (not
		// blended onto the fill) and blends that band onto what is behind the button.
		struct FRowState
		{
			const TCHAR* What;
			const FSlateBrush* Brush;
			bool bSelected;
		};
		const FRowState RowStates[] = {
			{TEXT("idle"), &IdleStyle.Normal, false}, {TEXT("idle hovered"), &IdleStyle.Hovered, false},
			{TEXT("idle pressed"), &IdleStyle.Pressed, false}, {TEXT("selected"), &SelectedStyle.Normal, true},
			{TEXT("selected hovered"), &SelectedStyle.Hovered, true},
			{TEXT("selected pressed"), &SelectedStyle.Pressed, true},
		};
		FLinearColor InsetFill = Get(TEXT("color.panelInset"));
		InsetFill.A = FMath::Min(InsetFill.A, LegibilityTestRowGroundAlpha);
		const TPair<const TCHAR*, FSrgb> Grounds[] = {
			{TEXT("the panel"), Panel}, {TEXT("the inset"), Over(FSrgb(), InsetFill)},
		};
		for (const TPair<const TCHAR*, FSrgb>& GroundEntry : Grounds)
		{
			const FSrgb& Ground = GroundEntry.Value;
			for (const FRowState& RowState : RowStates)
			{
				const FSrgb Plate = Over(Ground, Tint(*RowState.Brush));
				for (const TCHAR* Role : RowTextRoles)
				{
					const double Ratio = Contrast(Over(Plate, Get(Role)), Plate);
					TestTrue(FString::Printf(TEXT("%s %s on the %s row plate on %s is %.2f:1 (needs 4.5)"), Role,
						Variant, RowState.What, GroundEntry.Key, Ratio), Ratio >= 4.5);
				}
				const FSrgb Line = Over(Ground, Edge(*RowState.Brush));
				const double OnPlate = Contrast(Line, Plate);
				const double OnGround = Contrast(Line, Ground);
				TestTrue(FString::Printf(TEXT("%s: the %s outline on %s is %.2f:1 against its plate and %.2f:1 "
					"against the ground (needs 3)"), Variant, RowState.What, GroundEntry.Key, OnPlate, OnGround),
					OnPlate >= 3.0 && OnGround >= 3.0);
				// High contrast: a selected plate also steps up from its ground (the edge carries 3:1).
				if (bHighContrast && RowState.bSelected)
				{
					const double VsGround = Contrast(Plate, Ground);
					TestTrue(FString::Printf(TEXT("highContrast: the %s plate is %.2f:1 against %s (needs 2)"),
						RowState.What, VsGround, GroundEntry.Key), VsGround >= 2.0);
				}
			}

			// No idle state approaches the selection edge: the selected edge is wider, and a
			// different colour from every idle outline.
			const FSrgb SelectedLine = Over(Ground, Edge(SelectedStyle.Normal));
			for (const FRowState& RowState : RowStates)
			{
				if (RowState.bSelected)
				{
					continue;
				}
				TestTrue(FString::Printf(TEXT("%s: the selection edge is wider than the %s outline"), Variant,
					RowState.What), SelectedStyle.Normal.OutlineSettings.Width > RowState.Brush->OutlineSettings.Width);
				const double Difference = DeltaE(SelectedLine, Over(Ground, Edge(*RowState.Brush)));
				TestTrue(FString::Printf(TEXT("%s: the selection edge and the %s outline on %s differ by %.1f "
					"(needs 15)"), Variant, RowState.What, GroundEntry.Key, Difference), Difference >= 15.0);
			}
		}
		const FSrgb SelectedPlate = Over(Panel, Tint(SelectedStyle.Normal));

		// Hover must never read as selected: a different plate too.
		const double HoverVsSelected = Contrast(Over(Panel, Tint(IdleStyle.Hovered)), SelectedPlate);
		TestTrue(FString::Printf(TEXT("%s: a hovered plate differs from a selected one (%.2f:1, needs 1.1)"),
			Variant, HoverVsSelected), HoverVsSelected >= 1.1);
		// The pre-world's roster rows are the same selectable plate (ADR 0046 P3-29).
		UButton* SelectedRosterRow = NewObject<UButton>(GetTransientPackage());
		AcTextStyle::StyleRosterRow(SelectedRosterRow, true, false);
		TestTrue(FString::Printf(TEXT("%s: a selected roster row is the selected plate"), Variant),
			Tint(SelectedRosterRow->GetStyle().Normal).Equals(Tint(SelectedStyle.Normal)) &&
			Edge(SelectedRosterRow->GetStyle().Normal).Equals(Edge(SelectedStyle.Normal)));

		const FSrgb Backdrop = Over(FSrgb(), Get(TEXT("color.backdrop")));

		// The shell focus edge (color.text, 2 px): 3:1 against every plate and ground it rims, and
		// apart from the gold selection edge, which it runs ahead of.
		const FLinearColor Focus = AcUiKitStyle::ShellFocusEdge(bHighContrast);
		const TCHAR* const FocusBeside[] = {TEXT("color.panel"), TEXT("color.backdrop"), TEXT("color.panelRaised"),
			TEXT("color.selection"), TEXT("button.fill"), TEXT("button.primaryFill"), TEXT("button.compactFill"),
			TEXT("button.destructiveFill"), TEXT("button.disabledFill")};
		for (const TCHAR* Beside : FocusBeside)
		{
			const FSrgb Ground = FCString::Strcmp(Beside, TEXT("color.backdrop")) == 0 ? Backdrop : Over(Panel, Get(Beside));
			const double Ratio = Contrast(Over(Ground, Focus), Ground);
			TestTrue(FString::Printf(TEXT("%s: the shell focus edge on %s is %.2f:1 (needs 3)"), Variant, Beside, Ratio),
				Ratio >= 3.0);
		}
		const double FocusVsSelection = DeltaE(Over(Panel, Focus), Over(Panel, Get(TEXT("color.selectionEdge"))));
		TestTrue(FString::Printf(TEXT("%s: the shell focus edge and the selection edge differ by %.1f (needs 15)"),
			Variant, FocusVsSelection), FocusVsSelection >= 15.0);

		// An outline drawn from the accent with its own alpha (not a theme token): a primary
		// action's against the panel.
		const FButtonStyle Primary = AcUiKitStyle::MakeButtonStyle(
			AcUiKitStyle::ResolveButton(EAcUiButtonRole::Primary, bHighContrast), EAcUiButtonRole::Primary);
		struct FOutline
		{
			const TCHAR* What;
			FLinearColor Color;
			FSrgb Beside;
		};
		const FOutline Outlines[] = {
			{TEXT("the primary outline beside the panel"), Edge(Primary.Normal), Panel},
		};
		for (const FOutline& Outline : Outlines)
		{
			const double Ratio = Contrast(Over(Outline.Beside, Outline.Color), Outline.Beside);
			TestTrue(FString::Printf(TEXT("%s: %s is %.2f:1 (needs 3)"), Variant, Outline.What, Ratio), Ratio >= 3.0);
		}

	}

	// Deselecting repaints, and a theme reload repaints a built row's plate.
	AcUiPresentation::SetHighContrastOverride(PriorOverride);
	const bool bHighContrastInEffect = AcUiPresentation::IsHighContrast();
	UAcUiListRow* Plate = NewObject<UAcUiListRow>(GetTransientPackage());
	Plate->SetColumns({FAcUiListColumn()});
	Plate->TakeWidget();
	ON_SCOPE_EXIT { Plate->ReleaseSlateResources(true); };
	Plate->SetSelected(true);
	Plate->SetSelected(false);
	TestEqual(TEXT("a deselected plate is the raised panel"), Tint(Plate->GetStyle().Normal),
		Theme.Get(TEXT("color.panelRaised"), bHighContrastInEffect));
	Plate->SetSelected(true);
	const TSharedRef<const FAcUiResolvedTheme> Other = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":1,\"color\":{\"selection\":\"#102030\"}}"),
		FString(), TEXT("other.json"));
	AcUiTheme::Apply(Other);
	TestEqual(TEXT("a theme reload repaints a selected plate"), Tint(Plate->GetStyle().Normal),
		Other->Get(TEXT("color.selection"), bHighContrastInEffect));
	AcUiTheme::Apply(Original);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

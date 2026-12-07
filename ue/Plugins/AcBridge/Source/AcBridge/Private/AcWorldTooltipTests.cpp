#include "AcWorldTooltipModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcEscapeDismissable.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudPanel.h"
#include "AcMagicWidget.h"
#include "AcSettingsModel.h"
#include "AcUiHudZones.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiWindowFrame.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "AcWorldTooltipDomain.h"
#include "AcWorldTooltipWidget.h"
#include "MattekarPlayerSettings.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "Blueprint/WidgetTree.h"

// #2209 (ADR 0046 P4, WT-1): the world tooltip. The hover state, the lines and the placement are pure and
// tested on plain values; the surface test paints the widget to show it places itself on its zone and
// never blocks the world's pointer (no feedback loop with IsPointerOverHud).

namespace AcWorldTooltipTests
{
	bool Overlaps(const FBox2D& A, const FBox2D& B)
	{
		const double Tolerance = 0.01;
		return FMath::Min(A.Max.X, B.Max.X) - FMath::Max(A.Min.X, B.Min.X) > Tolerance &&
			FMath::Min(A.Max.Y, B.Max.Y) - FMath::Max(A.Min.Y, B.Min.Y) > Tolerance;
	}

	FBox2D Reserved(FName Id, const FVector2D& View)
	{
		FBox2D Rect(ForceInit);
		AcUiHudZones::FindReservedRect(Id, View, Rect);
		return Rect;
	}

	TArray<FString> Words(const FAcUiRichTooltipContent& Content)
	{
		TArray<FString> Lines;
		Content.ToText().ToString().ParseIntoArrayLines(Lines);
		return Lines;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipHoverTest,
	"Mattekar.UI.WorldTooltip.Hover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipHoverTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Drudge = 0x80001234u;
	constexpr uint32 Door = 0x7A9B0001u;
	FAcWorldTooltipHover Hover;
	TestEqual(TEXT("nothing under the pointer names nothing"), Hover.Update(10.0, 0u, false), 0u);
	TestEqual(TEXT("an object is not named on the first frame (the dwell)"), Hover.Update(10.0, Drudge, false), 0u);
	TestEqual(TEXT("nor before the dwell has passed"), Hover.Update(10.1, Drudge, false), 0u);
	TestEqual(TEXT("it is named once the pointer rests on it for the dwell"), Hover.Update(10.13, Drudge, false), Drudge);
	TestEqual(TEXT("another object replaces it at once"), Hover.Update(10.14, Door, false), Door);
	TestEqual(TEXT("a missed pick keeps the name through the grace"), Hover.Update(10.3, 0u, false), Door);
	TestEqual(TEXT("and until the grace has run out"), Hover.Update(10.43, 0u, false), Door);
	TestEqual(TEXT("then it hides"), Hover.Update(10.45, 0u, false), 0u);
	TestEqual(TEXT("a sweep across objects shows none before the dwell"), Hover.Update(11.0, Drudge, false), 0u);
	TestEqual(TEXT("(moving on starts the dwell again)"), Hover.Update(11.05, Door, false), 0u);
	TestEqual(TEXT("(and it counts from the new object)"), Hover.Update(11.12, Door, false), 0u);
	TestEqual(TEXT("(which it names after its own dwell)"), Hover.Update(11.18, Door, false), Door);
	TestEqual(TEXT("the pointer over the HUD hides it at once"), Hover.Update(11.2, Door, true), 0u);
	TestEqual(TEXT("and back over the world it dwells again"), Hover.Update(11.25, Door, false), 0u);
	TestEqual(TEXT("(named after the dwell)"), Hover.Update(11.4, Door, false), Door);
	Hover.Reset();
	TestEqual(TEXT("the bridge lost (a reset) forgets it"), Hover.GetShownIid(), 0u);
	TestEqual(TEXT("and the next object dwells"), Hover.Update(12.0, Drudge, false), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipContentTest,
	"Mattekar.UI.WorldTooltip.Content",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipContentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcWorldTooltipTests::Words;
	FAcWorldTooltipFacts Facts;
	Facts.Iid = 0x80001234u;
	TestTrue(TEXT("no name, nothing (never a raw id)"), AcWorldTooltipContent::Build(Facts).IsEmpty());
	Facts.Name = TEXT("   ");
	TestTrue(TEXT("a blank name is no name"), AcWorldTooltipContent::Build(Facts).IsEmpty());

	// A radar contact by name: its name alone (review 17: no kind line, the name says what it is).
	Facts.Name = TEXT("Drudge Skulker");
	Facts.Kind = EAcWorldTooltipKind::Creature;
	FAcUiRichTooltipContent Content = AcWorldTooltipContent::Build(Facts);
	TestTrue(TEXT("a creature: its name, no kind line"),
		Words(Content) == TArray<FString>({TEXT("Drudge Skulker")}));
	TestTrue(TEXT("the name is the title"), Content.Lines[0].Kind == EAcUiRichTooltipLineKind::Title);
	Facts.Kind = EAcWorldTooltipKind::Unknown;
	TestTrue(TEXT("an object the frame does not describe: its name alone too"),
		Words(AcWorldTooltipContent::Build(Facts)) == TArray<FString>({TEXT("Drudge Skulker")}));

	// The selection: "Selected" and its health, in tone.
	Facts.Kind = EAcWorldTooltipKind::Creature;
	Facts.bSelected = true;
	Facts.bHealthKnown = true;
	Facts.HealthFraction = 0.72f;
	Content = AcWorldTooltipContent::Build(Facts);
	TestTrue(TEXT("the selection says so, with its health"),
		Words(Content) == TArray<FString>({TEXT("Drudge Skulker"), TEXT("Selected"), TEXT("Health: 72%")}));
	TestEqual(TEXT("most of its health reads normal"), Content.Lines.Last().Tone, EAcUiTone::Normal);
	Facts.HealthFraction = 0.3f;
	TestEqual(TEXT("under a half, a warning"), AcWorldTooltipContent::Build(Facts).Lines.Last().Tone, EAcUiTone::Warning);
	Facts.HealthFraction = 0.1f;
	TestEqual(TEXT("under a quarter, negative"), AcWorldTooltipContent::Build(Facts).Lines.Last().Tone, EAcUiTone::Negative);
	Facts.bHealthKnown = false;
	TestTrue(TEXT("a selection with no health response yet: no health line"),
		Words(AcWorldTooltipContent::Build(Facts)) == TArray<FString>({TEXT("Drudge Skulker"), TEXT("Selected")}));

	// A matching appraisal: its vitals, the health from them.
	Facts.Health = {12, 40};
	Facts.Stamina = {80, 80};
	Facts.Mana = {0, 30};
	Content = AcWorldTooltipContent::Build(Facts);
	TestTrue(TEXT("an appraisal's vitals"), Words(Content) == TArray<FString>({TEXT("Drudge Skulker"),
		TEXT("Selected"), TEXT("Health: 12 / 40"), TEXT("Stamina: 80 / 80"), TEXT("Mana: 0 / 30")}));
	TestEqual(TEXT("its health in tone (12 of 40: a warning)"), Content.Lines[2].Tone, EAcUiTone::Warning);

	// The player: the name and the player's own vitals.
	FAcWorldTooltipFacts Self;
	Self.Iid = 0x50000001u;
	Self.Name = TEXT("+Rethree");
	Self.Kind = EAcWorldTooltipKind::Self;
	Self.Health = {120, 120};
	Self.Stamina = {90, 200};
	Self.Mana = {50, 100};
	TestTrue(TEXT("the player: name and vitals"), Words(AcWorldTooltipContent::Build(Self)) ==
		TArray<FString>({TEXT("+Rethree"), TEXT("Health: 120 / 120"), TEXT("Stamina: 90 / 200"),
			TEXT("Mana: 50 / 100")}));

	// A door: its name alone, no kind, distance or use hint (the user's review 17 example).
	FAcWorldTooltipFacts Door;
	Door.Iid = 0x7A9B0001u;
	Door.Name = TEXT("Door");
	Door.Kind = EAcWorldTooltipKind::Door;
	TestTrue(TEXT("a door: one line, its name"),
		Words(AcWorldTooltipContent::Build(Door)) == TArray<FString>({TEXT("Door")}));

	// v163: an appraised portal: its level restriction (a warning when the player falls outside it) and what
	// cannot be done with it.
	FAcWorldTooltipFacts Portal;
	Portal.Iid = 0x7808F00Du;
	Portal.Name = TEXT("Radiant Blood Gauntlet");
	Portal.Kind = EAcWorldTooltipKind::Unknown;
	Portal.LevelRestriction = FText::FromString(TEXT("Level 180 or greater"));
	Portal.bOutsideLevelRestriction = true;
	Portal.bNoSummon = true;
	Portal.bNoRecall = true;
	const FAcUiRichTooltipContent Gauntlet = AcWorldTooltipContent::Build(Portal);
	TestTrue(TEXT("a portal: its restriction, then what it refuses as badges (each read by its label)"), Words(Gauntlet) ==
		TArray<FString>({TEXT("Radiant Blood Gauntlet"), TEXT("Restricted to: Level 180 or greater"),
			TEXT("Can't be summoned, Can't be recalled or linked to")}));
	TestEqual(TEXT("outside it, a warning"), Gauntlet.Lines[1].Tone, EAcUiTone::Warning);
	const FAcUiRichTooltipLine& BadgeLine = Gauntlet.Lines.Last();
	TestEqual(TEXT("one badge line"), BadgeLine.Kind, EAcUiRichTooltipLineKind::Badges);
	const TArray<FName> LayerColors = {TEXT("color.portal"), TEXT("color.text"), TEXT("color.negative")};
	TestTrue(TEXT("each badge a violet portal, the motif in the text colour, a red strike"), BadgeLine.Badges.Num() == 2 &&
		!BadgeLine.Badges.ContainsByPredicate([&LayerColors](const FAcUiRichTooltipBadge& Badge)
		{
			if (Badge.Layers.Num() != LayerColors.Num())
			{
				return true;
			}
			for (int32 Index = 0; Index < LayerColors.Num(); ++Index)
			{
				if (Badge.Layers[Index].Texture == nullptr || Badge.Layers[Index].ColorToken != LayerColors[Index])
				{
					return true;
				}
			}
			return false;
		}));
	Portal.bOutsideLevelRestriction = false;
	Portal.bNoRecall = false;
	const FAcUiRichTooltipContent Within = AcWorldTooltipContent::Build(Portal);
	TestEqual(TEXT("inside it, normal"), Within.Lines[1].Tone, EAcUiTone::Normal);
	TestTrue(TEXT("summon alone"), Within.Lines.Last().Badges.Num() == 1 &&
		Within.Lines.Last().Badges[0].Label.ToString() == TEXT("Can't be summoned"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipPlacementTest,
	"Mattekar.UI.WorldTooltip.Placement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipPlacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcWorldTooltipTests;
	using AcWorldTooltipPlacement::Place;
	const FVector2D NoCursor = FVector2D::ZeroVector;
	// 1080p at UI Scale 1.0, 1.25 and 1.5, and 1280x720 at UI Scale 1.25 (1024x576 units).
	const FVector2D Layouts[] = {FVector2D(1920.0, 1080.0), FVector2D(1536.0, 864.0), FVector2D(1280.0, 720.0),
		FVector2D(1024.0, 576.0)};
	for (const FVector2D& View : Layouts)
	{
		const FString Case = FString::Printf(TEXT("%.0fx%.0f"), View.X, View.Y);
		const double Width = AcWorldTooltipPlacement::GetMaxWidth(EAcWorldTooltipAnchor::BottomRight, View);
		for (const double Height : {48.0, 120.0, 160.0})
		{
			const FBox2D Rect = Place(EAcWorldTooltipAnchor::BottomRight, View, FVector2D(Width, Height), NoCursor);
			const FString Label = FString::Printf(TEXT("%s, %.0f tall"), *Case, Height);
			TestTrue(Label + TEXT(": inside the viewport"),
				Rect.Min.X >= 0.0 && Rect.Min.Y >= 0.0 && Rect.Max.X <= View.X && Rect.Max.Y <= View.Y);
			for (const FName Id : {FName(TEXT("MenuBar")), FName(TEXT("ActionBar")), FName(TEXT("ItemShortcuts")),
				FName(TEXT("JumpBar"))})
			{
				TestFalse(Label + TEXT(": clear of ") + Id.ToString(), Overlaps(Rect, Reserved(Id, View)));
			}
			// It grows up from the zone's bottom-right corner, above the item shortcuts over the menu bar.
			const FBox2D Zone = Reserved(TEXT("WorldTooltip"), View);
			TestTrue(Label + TEXT(": pivoted at the zone's bottom-right"), Rect.Max.Equals(Zone.Max, 0.01));
			TestTrue(Label + TEXT(": above the item shortcuts"), Rect.Max.Y <= Reserved(TEXT("ItemShortcuts"), View).Min.Y);
		}
	}
	TestEqual(TEXT("at 1080p it is as wide as its zone"),
		AcWorldTooltipPlacement::GetMaxWidth(EAcWorldTooltipAnchor::BottomRight, FVector2D(1920.0, 1080.0)),
		AcWorldTooltipPlacement::GetZoneWidth(), 0.01);
	TestTrue(TEXT("at 1024 units it narrows to keep right of the slid cluster"),
		AcWorldTooltipPlacement::GetMaxWidth(EAcWorldTooltipAnchor::BottomRight, FVector2D(1024.0, 576.0)) <
		AcWorldTooltipPlacement::GetZoneWidth());

	// A bar the player moved over the zone (the item shortcuts at the bottom-right): it grows up from
	// above it, still right-aligned; a second panel above that lifts it again.
	{
		const FVector2D Full(1920.0, 1080.0);
		const FVector2D Tip(240.0, 80.0);
		const FBox2D Shortcuts(FVector2D(1560.0, 900.0), FVector2D(1910.0, 990.0));
		const FBox2D Plain = Place(EAcWorldTooltipAnchor::BottomRight, Full, Tip, NoCursor);
		const FBox2D Lifted = Place(EAcWorldTooltipAnchor::BottomRight, Full, Tip, NoCursor, {Shortcuts});
		TestTrue(TEXT("a bar over the zone lifts it clear, above the bar"),
			!Overlaps(Lifted, Shortcuts) && Lifted.Max.Y <= Shortcuts.Min.Y && Lifted.Max.X == Plain.Max.X);
		const FBox2D Higher(FVector2D(1700.0, 780.0), FVector2D(1900.0, 880.0));
		const FBox2D Twice = Place(EAcWorldTooltipAnchor::BottomRight, Full, Tip, NoCursor, {Shortcuts, Higher});
		TestTrue(TEXT("and a panel above that lifts it again"), !Overlaps(Twice, Shortcuts) && !Overlaps(Twice, Higher));
		const FBox2D Elsewhere(FVector2D(0.0, 0.0), FVector2D(300.0, 200.0));
		TestTrue(TEXT("a panel elsewhere changes nothing"),
			Place(EAcWorldTooltipAnchor::BottomRight, Full, Tip, NoCursor, {Elsewhere}).Min.Equals(Plain.Min));
	}

	// Text Scale 1.5 on 1280x720 at UI Scale 1.25 (1024x576 units): wider than the room right of the slid
	// combat cluster, it grows up from above the cluster instead; a panel above that it cannot clear
	// without leaving the viewport keeps it where it last fitted.
	{
		const FVector2D Narrow(1024.0, 576.0);
		const FVector2D Wide(351.0, 145.0);
		const FBox2D Radar = Reserved(TEXT("Radar"), Narrow);
		for (const bool bWithRadar : {false, true})
		{
			const TArray<FBox2D> Panels = bWithRadar ? TArray<FBox2D>({Radar}) : TArray<FBox2D>();
			const FBox2D Rect = Place(EAcWorldTooltipAnchor::BottomRight, Narrow, Wide, NoCursor, Panels);
			const FString Label = bWithRadar ? TEXT("oversized, radar shown") : TEXT("oversized");
			TestTrue(Label + TEXT(": inside the viewport"),
				Rect.Min.X >= 0.0 && Rect.Min.Y >= 0.0 && Rect.Max.X <= Narrow.X && Rect.Max.Y <= Narrow.Y);
			for (const FName Id : {FName(TEXT("MenuBar")), FName(TEXT("ActionBar")), FName(TEXT("ItemShortcuts")),
				FName(TEXT("JumpBar"))})
			{
				TestFalse(Label + TEXT(": clear of ") + Id.ToString(), Overlaps(Rect, Reserved(Id, Narrow)));
			}
		}
	}

	// At the cursor: below-right of the arrow, flipped at the edges, kept inside.
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Size(200.0, 80.0);
	FBox2D Rect = Place(EAcWorldTooltipAnchor::AtCursor, View, Size, FVector2D(500.0, 400.0));
	TestTrue(TEXT("at the cursor: offset below-right of the pointer"), Rect.Min.Equals(FVector2D(516.0, 420.0), 0.01));
	Rect = Place(EAcWorldTooltipAnchor::AtCursor, View, Size, FVector2D(1850.0, 400.0));
	TestTrue(TEXT("at the right edge it flips left of the pointer"), Rect.Max.X <= 1850.0 && Rect.Min.Y == 420.0);
	Rect = Place(EAcWorldTooltipAnchor::AtCursor, View, Size, FVector2D(500.0, 1050.0));
	TestTrue(TEXT("at the bottom edge it flips above the pointer"), Rect.Max.Y <= 1050.0 && Rect.Min.X == 516.0);
	Rect = Place(EAcWorldTooltipAnchor::AtCursor, View, Size, FVector2D(1910.0, 1075.0));
	TestTrue(TEXT("in the corner it flips both ways"), Rect.Max.X <= 1910.0 && Rect.Max.Y <= 1075.0);
	Rect = Place(EAcWorldTooltipAnchor::AtCursor, FVector2D(150.0, 60.0), Size, FVector2D(10.0, 10.0));
	TestTrue(TEXT("on a viewport smaller than it, its top-left stays on the viewport"), Rect.Min.Equals(FVector2D::ZeroVector));
	TestFalse(TEXT("Off has no place"), Place(EAcWorldTooltipAnchor::Off, View, Size, NoCursor).bIsValid != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipAccentTest,
	"Mattekar.UI.WorldTooltip.Accent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipAccentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	FLinearColor Accent = FLinearColor::Black;
	TestFalse(TEXT("no radar, no accent"), Model->FindContactAccent(0x80001234, Accent));
	FAcUiRadarState Radar;
	Radar.bValid = true;
	FAcUiRadarContact Contact;
	Contact.ObjectIid = 0x80001234;
	Contact.Color = FLinearColor(1.0f, 0.5f, 0.0f, 0.4f);
	Radar.Contacts.Add(Contact);
	FAcUiModelTestAccess::SetRadar(*Model, Radar);
	TestTrue(TEXT("a radar contact has its pip's accent"), Model->FindContactAccent(0x80001234, Accent));
	TestTrue(TEXT("the pip's hue, opaque"), Accent.Equals(FLinearColor(1.0f, 0.5f, 0.0f, 1.0f)));
	TestFalse(TEXT("another object has none"), Model->FindContactAccent(0x80005678, Accent));
	TestFalse(TEXT("nor does id 0"), Model->FindContactAccent(0, Accent));
	return true;
}

// The player is not on the radar and the roster is cleared in world: the name the character list showed
// before entering is kept for the player's own tooltip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipPlayerNameTest,
	"Mattekar.UI.WorldTooltip.PlayerName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipPlayerNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Player = 0x50000016u;
	UAcWorldTooltipDomain* Domain = NewObject<UAcWorldTooltipDomain>();
	TestTrue(TEXT("with nothing remembered the player has no name"), Domain->GatherFacts(Player, Player, nullptr).Name.IsEmpty());
	UAcPreWorldDomain* PreWorld = FAcUiModelTestAccess::MakePreWorldDomain();
	FAcPreWorldIdentityValue Identity;
	Identity.Gid = Player;
	Identity.RawName = TEXT("+Rethree");
	Identity.DisplayName = TEXT("+Rethree");
	FAcUiModelTestAccess::SetPreWorldRoster(*PreWorld->GetModel(), AC_PREWORLD_MODE_CHARACTER_LIST, Player, 11u, {Identity});
	Domain->RememberPlayerNames(PreWorld->GetModel(), 0u);
	FAcUiModelTestAccess::SetPreWorldRoster(*PreWorld->GetModel(), AC_PREWORLD_MODE_IN_WORLD, Player, 11u, {});
	TestTrue(TEXT("in world the roster is gone"), PreWorld->GetModel()->GetIdentities().IsEmpty());
	Domain->RememberPlayerNames(PreWorld->GetModel(), Player);
	const FAcWorldTooltipFacts Facts = Domain->GatherFacts(Player, Player, nullptr);
	TestEqual(TEXT("but the player keeps the name the character list showed"), Facts.Name, FString(TEXT("+Rethree")));
	TestEqual(TEXT("as You"), Facts.Kind, EAcWorldTooltipKind::Self);
	TestTrue(TEXT("another object is not given it"), Domain->GatherFacts(0x80001234u, Player, nullptr).Name.IsEmpty());

	// A pose's health wins over the player's live current / max (the gallery's and tooling's percentage).
	FAcWorldTooltipFacts Live = Facts;
	Live.Health = {316, 316};
	FAcWorldTooltipPose Pose;
	Pose.Iid = Player;
	Pose.Name = TEXT("Synthetic Drudge Skulker");
	Pose.Kind = EAcWorldTooltipKind::Creature;
	Pose.HealthPercent = 72;
	UAcWorldTooltipDomain::ApplyPose(Pose, Live);
	TestTrue(TEXT("a posed health shows as the selection's percentage"),
		AcWorldTooltipContent::Build(Live).ToText().ToString().Contains(TEXT("Health: 72%")));
	TestEqual(TEXT("with no posed level the live one stays"), Live.Level, Facts.Level);
	FAcWorldTooltipFacts Levelled = Live;
	Pose.Level = 40;
	UAcWorldTooltipDomain::ApplyPose(Pose, Levelled);
	TestEqual(TEXT("a posed level is the one framed"), Levelled.Level, 40);
	TestTrue(TEXT("a posed creature has a level to frame"), Levelled.bLevelExpected);
	TestTrue(TEXT("and a level change is a change of facts (the tooltip rebuilds)"), Levelled != Live);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipSurfaceTest,
	"Mattekar.UI.WorldTooltip.Surface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipSurfaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("WorldTooltip"));
	if (!TestNotNull(TEXT("registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a read-only HUD element of server-authored names in its own zone"),
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->Control == EAcUiPanelControl::ReadOnly &&
		Descriptor->bServerAuthoredText && Descriptor->DefaultZone == EAcUiZone::WorldTooltip &&
		Descriptor->ToggleAction.IsNone());
	const FAcUiPanelZ Z = UAcUiWindowManager::ResolvePanelZ(TEXT("WorldTooltip"), EAcUiPresentSource::FirstParty);
	TestTrue(TEXT("the top HUD row, under every window"), Z.Normal == AcUiZBands::HudZ(AcUiZBands::EHudRow::WorldTooltip) &&
		Z.Normal < AcUiZBands::WindowFirst);
	TestFalse(TEXT("its zone is no longer reserved"), AcUiHudZones::IsReservedId(TEXT("WorldTooltip")));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the widget checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcWorldTooltipWidget* Widget = CreateWidget<UAcWorldTooltipWidget>(Viewport.World, UAcWorldTooltipWidget::StaticClass());
	if (!TestNotNull(TEXT("created"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	TestTrue(TEXT("presented"), Manager->Present(Widget));
	TestFalse(TEXT("takes no keyboard focus"), Widget->IsFocusable());
	TestNull(TEXT("is nothing Escape dismisses"), Cast<IAcEscapeDismissable>(Widget));
	TestEqual(TEXT("hidden until something is named"), Widget->GetVisibility(), ESlateVisibility::Collapsed);

	FAcWorldTooltipFacts Facts;
	Facts.Iid = 0x80001234u;
	Facts.Name = TEXT("Drudge Skulker");
	Facts.Kind = EAcWorldTooltipKind::Creature;
	const FAcUiRichTooltipContent Content = AcWorldTooltipContent::Build(Facts);
	const FIntPoint Size(1920, 1080);
	PaintHudLayoutTestViewport(Viewport, Size);
	Widget->Show(Content, FLinearColor(1.0f, 0.2f, 0.2f), EAcWorldTooltipAnchor::BottomRight, TOptional<FVector2D>());
	TestEqual(TEXT("a name passes the pointer through"), Widget->GetVisibility(), ESlateVisibility::HitTestInvisible);
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		PaintHudLayoutTestViewport(Viewport, Size);
		Widget->NativeTick(Widget->GetCachedGeometry(), 0.0f);
	}
	PaintHudLayoutTestViewport(Viewport, Size);
	FBox2D Placed(ForceInit);
	if (!TestTrue(TEXT("placed"), Widget->GetPlacedRect(Placed)))
	{
		return false;
	}
	const FBox2D Zone = AcWorldTooltipTests::Reserved(TEXT("WorldTooltip"), FVector2D(Size));
	TestTrue(FString::Printf(TEXT("its bottom-right on the zone's (%.1f,%.1f; zone %.1f,%.1f)"), Placed.Max.X, Placed.Max.Y,
		Zone.Max.X, Zone.Max.Y), Placed.Max.Equals(Zone.Max, 0.5));
	TestTrue(TEXT("as tall as its lines, under the zone's height"), Placed.GetSize().Y > 10.0 && Placed.GetSize().Y < 148.0);
	const FAcHudPanelDiagnostics Diagnostics = Widget->GetHudPanelDiagnostics();
	TestTrue(TEXT("the registry sees its plate where it was placed"), Diagnostics.bHasFrame &&
		Diagnostics.FrameAbsolutePosition.Equals(Placed.Min, 0.5));
	const FAcHudPanelLayoutFacts Facts2 = Widget->MeasureLayoutFacts();
	TestTrue(TEXT("and takes no part in the HUD layout (no grip, no placement)"),
		Facts2.DragHandle.Kind == EAcHudDragHandleKind::None && !Facts2.bCapturedDefault);
	// No feedback loop: the shown tooltip under the pointer is not the HUD, so it does not hide itself.
	TestFalse(TEXT("a shown tooltip never blocks the world's pointer"), UAcHudPanel::IsPointerOverHud(Placed.GetCenter()));

	// At Text Scale 1.5 the lines want more than the zone's width: the plate widens (growing left) rather
	// than clip them.
	{
		AcUiPresentation::SetTextScaleOverride(1.5f);
		ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(TOptional<float>()); };
		FAcWorldTooltipFacts Long = Facts;
		Long.Name = TEXT("Synthetic Drudge Skulker");
		Long.bSelected = true;
		Long.Health = {95, 110};
		Widget->Show(AcWorldTooltipContent::Build(Long), TOptional<FLinearColor>(), EAcWorldTooltipAnchor::BottomRight,
			TOptional<FVector2D>());
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			PaintHudLayoutTestViewport(Viewport, Size);
			Widget->NativeTick(Widget->GetCachedGeometry(), 0.0f);
		}
		PaintHudLayoutTestViewport(Viewport, Size);
		TestTrue(TEXT("placed at Text Scale 1.5"), Widget->GetPlacedRect(Placed));
		TestTrue(FString::Printf(TEXT("at Text Scale 1.5 the plate is as wide as its lines want (%.1f)"), Placed.GetSize().X),
			Placed.GetSize().X >= AcUiKitMetrics::RichTooltipMinWidth * 1.5f);
		TestTrue(TEXT("and still pivots on the zone's bottom-right"), Placed.Max.Equals(Zone.Max, 0.5));
	}

	// #2345: a long line (an estimated effect) wraps inside the plate on its zone, at a full and a small viewport,
	// rather than running out of it (and off the screen's right edge).
	{
		FAcWorldTooltipFacts Estimated = Facts;
		Estimated.bSelected = true;
		Estimated.Health = {110, 110};
		Estimated.EstimatedEffects.Add(TEXT("Fire Vulnerability Other VI -- estimated, ~2:10 left (from your cast)"));
		const UWidget* BodyWidget = Widget->WidgetTree->FindWidget(TEXT("WorldTooltipBody"));
		if (!TestNotNull(TEXT("the body"), BodyWidget))
		{
			return false;
		}
		for (const FIntPoint View : {FIntPoint(1920, 1080), FIntPoint(1131, 580)})
		{
			Widget->Show(AcWorldTooltipContent::Build(Estimated), TOptional<FLinearColor>(),
				EAcWorldTooltipAnchor::BottomRight, TOptional<FVector2D>(), 275);
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				PaintHudLayoutTestViewport(Viewport, View);
				Widget->NativeTick(Widget->GetCachedGeometry(), 0.0f);
			}
			PaintHudLayoutTestViewport(Viewport, View);
			if (!TestTrue(FString::Printf(TEXT("placed at %dx%d"), View.X, View.Y), Widget->GetPlacedRect(Placed)))
			{
				continue;
			}
			// The body sits after the accent (3) and inside the padding (8 + 10), and the level's box after it (its
			// padding 8 on the right).
			const UWidget* LevelWidget = Widget->WidgetTree->FindWidget(TEXT("WorldTooltipLevel"));
			TestTrue(TEXT("the level is framed"), LevelWidget != nullptr && LevelWidget->IsVisible() &&
				Widget->GetShownLevel() == 275);
			const double LevelWidth = LevelWidget != nullptr ? LevelWidget->GetDesiredSize().X + 8.0 : 0.0;
			const double LinesWidth = BodyWidget->GetDesiredSize().X + 21.0 + LevelWidth;
			TestTrue(FString::Printf(TEXT("at %dx%d the lines (%.1f) fit the plate (%.1f)"), View.X, View.Y, LinesWidth,
				Placed.GetSize().X), LinesWidth <= Placed.GetSize().X + 0.5);
			TestTrue(TEXT("and the plate stays on the screen"), Placed.Max.X <= View.X + 0.5);
		}
	}

	// At the cursor (a posed pointer): beside it.
	Widget->Show(Content, TOptional<FLinearColor>(), EAcWorldTooltipAnchor::AtCursor, FVector2D(600.0, 300.0));
	TestEqual(TEXT("with no level given the box is gone"), Widget->GetShownLevel(), 0);
	PaintHudLayoutTestViewport(Viewport, Size);
	Widget->NativeTick(Widget->GetCachedGeometry(), 0.0f);
	TestTrue(TEXT("at the cursor, offset from the pointer"), Widget->GetPlacedRect(Placed) &&
		Placed.Min.Equals(FVector2D(600.0, 300.0) + AcWorldTooltipPlacement::CursorOffset, 0.5));

	// A creature whose level is not known yet shows "???" in the box, and the plate keeps its size when the level
	// arrives (no pop).
	auto PlacedWidth = [&](int32 Level, bool bExpected)
	{
		Widget->Show(Content, TOptional<FLinearColor>(), EAcWorldTooltipAnchor::BottomRight, TOptional<FVector2D>(), Level,
			bExpected);
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			PaintHudLayoutTestViewport(Viewport, Size);
			Widget->NativeTick(Widget->GetCachedGeometry(), 0.0f);
		}
		FBox2D Rect(ForceInit);
		Widget->GetPlacedRect(Rect);
		return Rect.GetSize().X;
	};
	const double UnknownWidth = PlacedWidth(0, true);
	TestTrue(TEXT("an expected level not yet known shows ???"), Widget->IsShowingUnknownLevel() && Widget->GetShownLevel() == 0);
	const double KnownWidth = PlacedWidth(12, true);
	TestTrue(TEXT("then the level"), !Widget->IsShowingUnknownLevel() && Widget->GetShownLevel() == 12);
	TestTrue(FString::Printf(TEXT("and the plate keeps its width (%.1f -> %.1f)"), UnknownWidth, KnownWidth),
		FMath::IsNearlyEqual(UnknownWidth, KnownWidth, 0.5));
	PlacedWidth(0, false);
	TestFalse(TEXT("nothing with a level, no box"), Widget->IsShowingUnknownLevel() || Widget->GetShownLevel() != 0);
	Widget->Show(Content, TOptional<FLinearColor>(), EAcWorldTooltipAnchor::Off, TOptional<FVector2D>());
	TestEqual(TEXT("Off hides it"), Widget->GetVisibility(), ESlateVisibility::Collapsed);
	Widget->Show(FAcUiRichTooltipContent(), TOptional<FLinearColor>(), EAcWorldTooltipAnchor::BottomRight,
		TOptional<FVector2D>());
	TestFalse(TEXT("and no lines hide it"), Widget->IsShowing());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipAnchorSettingTest,
	"Mattekar.Settings.WorldTooltipAnchor.TransactionAndPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipAnchorSettingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("the world tooltip defaults to Bottom Right"), Settings->GetWorldTooltipAnchor(),
		EAcWorldTooltipAnchor::BottomRight);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().WorldTooltipAnchor = EAcWorldTooltipAnchor::AtCursor;
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->RestoreDraft();
	TestEqual(TEXT("cancel restores the committed anchor"), Model->GetDraft().WorldTooltipAnchor,
		EAcWorldTooltipAnchor::BottomRight);
	Model->EditDraft().WorldTooltipAnchor = EAcWorldTooltipAnchor::Off;
	Model->GetDraft().ApplyTo(*Settings);
	TestEqual(TEXT("apply reaches the runtime setting"), Settings->GetWorldTooltipAnchor(), EAcWorldTooltipAnchor::Off);
	Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic);
	TestEqual(TEXT("a presentation profile leaves it"), Settings->GetWorldTooltipAnchor(), EAcWorldTooltipAnchor::Off);

	FMattekarLocalSettingsValues Broken = Model->GetDraft();
	Broken.WorldTooltipAnchor = static_cast<EAcWorldTooltipAnchor>(9);
	Broken.Validate();
	TestEqual(TEXT("an unknown value repairs to Bottom Right"), Broken.WorldTooltipAnchor, EAcWorldTooltipAnchor::BottomRight);

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("WorldTooltipAnchorTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SetWorldTooltipAnchor(EAcWorldTooltipAnchor::AtCursor);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestEqual(TEXT("the anchor round-trips"), Settings->GetWorldTooltipAnchor(), EAcWorldTooltipAnchor::AtCursor);
	Settings->ResetPlayerFacingDefaults();
	Cache.SetFile(Filename, &Empty);
	Settings->LoadConfig(Load);
	TestEqual(TEXT("an older profile without the key reads Bottom Right"), Settings->GetWorldTooltipAnchor(),
		EAcWorldTooltipAnchor::BottomRight);
	Model->SetDefaultsDraft();
	TestEqual(TEXT("Reset to defaults restores Bottom Right"), Model->GetDraft().WorldTooltipAnchor,
		EAcWorldTooltipAnchor::BottomRight);
	return true;
}

// #2199 (WT-2): a name no local source has comes from the bridge name query's cache, the player's own
// iid included; a local name wins over the query's, and the queried item type gives a kind no flag gave.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipQueriedNameTest,
	"Mattekar.UI.WorldTooltip.QueriedName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipQueriedNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Player = 0x50000016u;
	constexpr uint32 Corpse = 0x800001E6u;
	constexpr uint32 Rat = 0x80000180u;
	UAcWorldTooltipDomain* Domain = NewObject<UAcWorldTooltipDomain>();
	FAcWorldNameQuery& Query = Domain->GetNameQueryForTesting();
	const auto Answer = [&Query](uint32 Iid, uint32 Seq, const TCHAR* Name, uint32 ItemType)
	{
		Query.NoteRequested(Iid, Seq, 1.0);
		FAcWorldNameAckState Ack;
		Ack.BridgeEpoch = 7u;
		Ack.RequestSeq = Seq;
		Ack.Iid = Iid;
		Ack.Result = AC_WORLD_NAME_NAMED;
		Ack.Name = Name;
		Ack.ItemType = ItemType;
		return Query.ObserveAck(Ack, 1.0);
	};
	Query.SetEpoch(7u);
	TestTrue(TEXT("no local source and nothing cached: no name (the tick asks the bridge)"),
		Domain->GatherFacts(Corpse, Player, nullptr).Name.IsEmpty());
	TestTrue(TEXT("the corpse is answered"), Answer(Corpse, 1u, TEXT("Corpse of Brown Rat"), 0x200u));
	const FAcWorldTooltipFacts CorpseFacts = Domain->GatherFacts(Corpse, Player, nullptr);
	TestEqual(TEXT("the cached name names it"), CorpseFacts.Name, FString(TEXT("Corpse of Brown Rat")));
	TestEqual(TEXT("and its item type makes it an item"), CorpseFacts.Kind, EAcWorldTooltipKind::Item);
	TestTrue(TEXT("a creature is answered"), Answer(Rat, 2u, TEXT("Brown Rat"), 0x10u));
	TestEqual(TEXT("its item type makes it a creature"), Domain->GatherFacts(Rat, Player, nullptr).Kind,
		EAcWorldTooltipKind::Creature);

	// The player unselected, with nothing remembered: the query answers the player's own iid.
	TestTrue(TEXT("the player is answered"), Answer(Player, 3u, TEXT("+Rethree"), 0x10u));
	const FAcWorldTooltipFacts Self = Domain->GatherFacts(Player, Player, nullptr);
	TestEqual(TEXT("the player is named by the query"), Self.Name, FString(TEXT("+Rethree")));
	TestEqual(TEXT("and stays You"), Self.Kind, EAcWorldTooltipKind::Self);

	// A local source wins: the name the character list showed beats the query's.
	UAcPreWorldDomain* PreWorld = FAcUiModelTestAccess::MakePreWorldDomain();
	FAcPreWorldIdentityValue Identity;
	Identity.Gid = Player;
	Identity.RawName = TEXT("+Remembered");
	Identity.DisplayName = TEXT("+Remembered");
	FAcUiModelTestAccess::SetPreWorldRoster(*PreWorld->GetModel(), AC_PREWORLD_MODE_CHARACTER_LIST, Player, 11u, {Identity});
	Domain->RememberPlayerNames(PreWorld->GetModel(), 0u);
	TestEqual(TEXT("the remembered (local) name wins over the query's"), Domain->GatherFacts(Player, Player, nullptr).Name,
		FString(TEXT("+Remembered")));

	// The bridge lost: the cache goes with it.
	Domain->OnBridgeLost();
	TestTrue(TEXT("after the bridge is lost the corpse is unnamed again"), Domain->GatherFacts(Corpse, Player, nullptr).Name.IsEmpty());
	return true;
}

// #2214: one rule for a stack's name whichever source has it. For an object the frame does not call the
// player, a creature or a door, the client's NAME_APPROPRIATE answer wins over a local (radar) name, which
// stands in until it answers; a creature keeps its local name. The domain feeds the inventory generation
// to the query as its stack signal.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipStackNameTest,
	"Mattekar.UI.WorldTooltip.StackName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipStackNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Stack = 0x800002D1u;
	TestTrue(TEXT("an unknown-kind object prefers the client's name"),
		UAcWorldTooltipDomain::PrefersClientName(EAcWorldTooltipKind::Unknown));
	TestTrue(TEXT("so does an item"), UAcWorldTooltipDomain::PrefersClientName(EAcWorldTooltipKind::Item));
	TestFalse(TEXT("a creature does not"), UAcWorldTooltipDomain::PrefersClientName(EAcWorldTooltipKind::Creature));
	TestFalse(TEXT("nor the player"), UAcWorldTooltipDomain::PrefersClientName(EAcWorldTooltipKind::Self));
	TestFalse(TEXT("nor a door"), UAcWorldTooltipDomain::PrefersClientName(EAcWorldTooltipKind::Door));

	FAcWorldNameEntry Plural;
	Plural.Name = TEXT("Pyreals");
	Plural.ItemType = 0x40u;
	const auto Resolve = [Stack](const TCHAR* LocalName, const FAcWorldNameEntry* Entry, EAcWorldTooltipKind Kind)
	{
		FAcWorldTooltipFacts Facts;
		Facts.Iid = Stack;
		Facts.Kind = Kind;
		Facts.Name = LocalName;
		UAcWorldTooltipDomain::ApplyQueriedName(Entry, UAcWorldTooltipDomain::PrefersClientName(Kind), Facts);
		return Facts;
	};
	const FAcWorldTooltipFacts OnRadar = Resolve(TEXT("Pyreal"), &Plural, EAcWorldTooltipKind::Unknown);
	const FAcWorldTooltipFacts OffRadar = Resolve(TEXT(""), &Plural, EAcWorldTooltipKind::Unknown);
	TestEqual(TEXT("a stack the radar names reads the client's plural"), OnRadar.Name, FString(TEXT("Pyreals")));
	TestEqual(TEXT("the same as one the radar does not have"), OffRadar.Name, OnRadar.Name);
	TestEqual(TEXT("and its item type makes it an item"), OnRadar.Kind, EAcWorldTooltipKind::Item);
	TestEqual(TEXT("before the answer the radar's name stands in"),
		Resolve(TEXT("Pyreal"), nullptr, EAcWorldTooltipKind::Unknown).Name, FString(TEXT("Pyreal")));
	FAcWorldNameEntry Unknown;
	TestEqual(TEXT("an unknown answer leaves the local name"),
		Resolve(TEXT("Pyreal"), &Unknown, EAcWorldTooltipKind::Unknown).Name, FString(TEXT("Pyreal")));
	FAcWorldNameEntry Rats;
	Rats.Name = TEXT("Brown Rats");
	TestEqual(TEXT("a creature keeps its local name"),
		Resolve(TEXT("Brown Rat"), &Rats, EAcWorldTooltipKind::Creature).Name, FString(TEXT("Brown Rat")));

	// The domain's tick feeds the inventory generation to its query: a change marks the cached name stale.
	UAcWorldTooltipDomain* Domain = NewObject<UAcWorldTooltipDomain>();
	FAcWorldNameQuery& Query = Domain->GetNameQueryForTesting();
	Domain->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	Query.NoteRequested(Stack, 1u, 1.0);
	FAcWorldNameAckState Ack;
	Ack.BridgeEpoch = 7u;
	Ack.RequestSeq = 1u;
	Ack.Iid = Stack;
	Ack.Result = AC_WORLD_NAME_NAMED;
	Ack.Name = TEXT("Pyreals");
	Ack.ItemType = 0x40u;
	TestTrue(TEXT("the stack is answered"), Query.ObserveAck(Ack, 1.0));
	Domain->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.1);
	TestFalse(TEXT("the same generation leaves it fresh"), Query.Find(Stack)->bStale);
	TestEqual(TEXT("and the tooltip names it the client's way"), Domain->GatherFacts(Stack, 0u, nullptr).Name,
		FString(TEXT("Pyreals")));
	Domain->TickNameQuery(7u, 11u, nullptr, nullptr, 0u, 1.2);
	TestTrue(TEXT("a new generation marks it stale"), Query.Find(Stack)->bStale);
	TestTrue(TEXT("so it is asked again"), Query.ShouldRequest(Stack, 1.2));
	return true;
}

// WT-1 carried (#2210): the tooltip hides while the pointer is over a HUD panel. This drives the domain's
// own pointer input (UpdateShownForPointer, which the tick feeds Slate's cursor) against a real presented
// window, so a regression in the IsPointerOverHud wiring shows here, not only in review.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTooltipHidesOverHudTest,
	"Mattekar.UI.WorldTooltip.HidesOverHud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTooltipHidesOverHudTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted HUD checks are skipped"));
		return true;
	}
	constexpr uint32 Door = 0x7A9B401Fu;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("a window to point at"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	Manager->Present(Magic);
	Magic->SetMagicOpen(true);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UAcHudPanel* Panel = Magic;
	Panel->NativeTick(Magic->GetCachedGeometry(), 0.0f);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	if (!TestNotNull(TEXT("its frame"), Frame))
	{
		return false;
	}
	const FGeometry& Geometry = Frame->GetCachedGeometry();
	const FVector2D OverHud = FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5));
	const FVector2D FrameMin = FVector2D(Geometry.LocalToAbsolute(FVector2D::ZeroVector));
	const FVector2D FrameMax = FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize())));
	const FVector2D OverWorld(FrameMin.X > 200.0 ? FrameMin.X - 100.0 : FrameMax.X + 100.0, OverHud.Y);
	if (!TestTrue(TEXT("the window's centre is over the HUD"), UAcHudPanel::IsPointerOverHud(OverHud)) ||
		!TestFalse(TEXT("beside it is the world"), UAcHudPanel::IsPointerOverHud(OverWorld)))
	{
		return false;
	}

	UAcWorldTooltipDomain* Domain = NewObject<UAcWorldTooltipDomain>();
	TestEqual(TEXT("over the HUD nothing is named"), Domain->UpdateShownForPointer(10.0, Door, OverHud, false, false), 0u);
	TestEqual(TEXT("not even after the dwell"), Domain->UpdateShownForPointer(10.5, Door, OverHud, false, false), 0u);
	TestEqual(TEXT("over the world it dwells"), Domain->UpdateShownForPointer(11.0, Door, OverWorld, false, false), 0u);
	TestEqual(TEXT("then names the object"), Domain->UpdateShownForPointer(11.2, Door, OverWorld, false, false), Door);
	TestEqual(TEXT("onto the window it hides at once"), Domain->UpdateShownForPointer(11.25, Door, OverHud, false, false), 0u);
	TestEqual(TEXT("(back over the world it dwells again)"), Domain->UpdateShownForPointer(11.3, Door, OverWorld, false, false), 0u);
	TestEqual(TEXT("(and names it)"), Domain->UpdateShownForPointer(11.5, Door, OverWorld, false, false), Door);
	TestEqual(TEXT("an item drag hides it too"), Domain->UpdateShownForPointer(11.55, Door, OverWorld, true, false), 0u);

	// Closed, the window's place is the world again.
	Magic->SetMagicOpen(false);
	TestEqual(TEXT("a closed window does not hide it (dwell)"), Domain->UpdateShownForPointer(12.0, Door, OverHud, false, false), 0u);
	TestEqual(TEXT("(named over the closed window's place)"), Domain->UpdateShownForPointer(12.2, Door, OverHud, false, false), Door);
	return true;
}

#endif

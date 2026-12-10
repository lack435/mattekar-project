#include "AcUiPresentation.h"
#include "AcUiTheme.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcTextStyle.h"
#include "AcUiThemeLibrary.h"
#include "Kit/AcUiKitStyle.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/TextBlock.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace
{
	/**
	 * What Slate actually draws: vertex colours are packed to 8-bit sRGB (ElementBatcher's
	 * PackVertexColor), so equal packs are identical pixels.
	 */
	bool SamePixels(FAutomationTestBase& Test, const FString& What, const FLinearColor& Actual,
		const FLinearColor& Expected)
	{
		const FColor A = Actual.ToFColor(true);
		const FColor E = Expected.ToFColor(true);
		return Test.TestEqual(What + TEXT(" (8-bit sRGB)"), A, E);
	}

	const TCHAR* const TestPalette = TEXT(
		"{\"schema\":\"mattekar.brand.palette\",\"version\":1,"
		"\"colors\":[{\"name\":\"horn\",\"hex\":\"#c9a86a\",\"role\":\"r\"}],"
		"\"tints\":[{\"name\":\"fur_shade\",\"hex\":\"#d6c8a8\",\"role\":\"r\"}]}");

	FString ThemeDocument(const FString& Body)
	{
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":1%s%s}"),
			Body.IsEmpty() ? TEXT("") : TEXT(","), *Body);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeDefaultsMirrorTest,
	"Mattekar.UI.Theme.DefaultsMatchShippedFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeDefaultsMirrorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The C++ defaults are the missing-file fallback: they must draw what the shipped file
	// (with its palette) draws, so a missing or rejected file never changes the look.
	const TSharedRef<const FAcUiResolvedTheme> Defaults = AcUiTheme::Resolve(FString(), FString(), TEXT("defaults"));
	const TSharedRef<const FAcUiResolvedTheme> Shipped = AcUiTheme::LoadFromDisk();
	TestTrue(TEXT("the shipped theme.json loads"), Shipped->bFileLoaded);
	TestEqual(TEXT("the shipped theme.json rejects nothing"), Shipped->Rejected.Num(), 0);
	for (const FName& Token : AcUiTheme::GetTokens())
	{
		for (const bool bHighContrast : {false, true})
		{
			const FString What = FString::Printf(TEXT("%s %s"), *Token.ToString(),
				bHighContrast ? TEXT("highContrast") : TEXT("normal"));
			const FLinearColor* Default = Defaults->Find(Token, bHighContrast);
			const FLinearColor* File = Shipped->Find(Token, bHighContrast);
			if (!TestNotNull(What + TEXT(" default"), Default) || !TestNotNull(What + TEXT(" file"), File))
			{
				continue;
			}
			SamePixels(*this, What + TEXT(" default == file"), *Default, *File);
			TestEqual(What + TEXT(" alpha default == file"), Default->A, File->A, 0.0005f);
		}
	}
	// The `face` group has its own mirror (Mattekar.UI.Theme.Fonts.FaceTokens).

	// Every palette role reaches its token through AcTextStyle (the table order is right).
	const TPair<AcTextStyle::EAcPaletteRole, const TCHAR*> Roles[] = {
		{AcTextStyle::EAcPaletteRole::Backdrop, TEXT("color.backdrop")},
		{AcTextStyle::EAcPaletteRole::PanelInset, TEXT("color.panelInset")},
		{AcTextStyle::EAcPaletteRole::PanelDanger, TEXT("color.panelDanger")},
		{AcTextStyle::EAcPaletteRole::PanelPositive, TEXT("color.panelPositive")},
		{AcTextStyle::EAcPaletteRole::Panel, TEXT("color.panel")},
		{AcTextStyle::EAcPaletteRole::PanelRaised, TEXT("color.panelRaised")},
		{AcTextStyle::EAcPaletteRole::Accent, TEXT("color.accent")},
		{AcTextStyle::EAcPaletteRole::AccentStrong, TEXT("color.accentStrong")},
		{AcTextStyle::EAcPaletteRole::AccentPlate, TEXT("color.accentPlate")},
		{AcTextStyle::EAcPaletteRole::Text, TEXT("color.text")},
		{AcTextStyle::EAcPaletteRole::TextMuted, TEXT("color.textMuted")},
		{AcTextStyle::EAcPaletteRole::Lore, TEXT("color.lore")},
		{AcTextStyle::EAcPaletteRole::Warning, TEXT("color.warning")},
		{AcTextStyle::EAcPaletteRole::Positive, TEXT("color.positive")},
		{AcTextStyle::EAcPaletteRole::Negative, TEXT("color.negative")},
		{AcTextStyle::EAcPaletteRole::Info, TEXT("color.info")},
		{AcTextStyle::EAcPaletteRole::Selection, TEXT("color.selection")},
		{AcTextStyle::EAcPaletteRole::VitalHealth, TEXT("meter.health")},
		{AcTextStyle::EAcPaletteRole::VitalStamina, TEXT("meter.stamina")},
		{AcTextStyle::EAcPaletteRole::VitalMana, TEXT("meter.mana")},
		{AcTextStyle::EAcPaletteRole::PowerTrack, TEXT("meter.powerTrack")},
		{AcTextStyle::EAcPaletteRole::DocumentGround, TEXT("document.ground")},
		{AcTextStyle::EAcPaletteRole::DocumentInk, TEXT("document.ink")},
		{AcTextStyle::EAcPaletteRole::DocumentInkMuted, TEXT("document.inkMuted")},
		{AcTextStyle::EAcPaletteRole::DocumentRule, TEXT("document.rule")},
		{AcTextStyle::EAcPaletteRole::DocumentLink, TEXT("document.link")},
	};
	const FAcUiResolvedTheme& Current = AcUiTheme::Get();
	for (const TPair<AcTextStyle::EAcPaletteRole, const TCHAR*>& Role : Roles)
	{
		for (const bool bHighContrast : {false, true})
		{
			TestEqual(FString::Printf(TEXT("role %d -> %s"), static_cast<int32>(Role.Key), Role.Value),
				AcTextStyle::PaletteColor(Role.Key, bHighContrast), Current.Get(Role.Value, bHighContrast));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemePartialFileTest,
	"Mattekar.UI.Theme.PartialFileKeepsDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemePartialFileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Defaults = AcUiTheme::Resolve(FString(), FString(), TEXT("defaults"));
	const TSharedRef<const FAcUiResolvedTheme> Partial = AcUiTheme::Resolve(
		ThemeDocument(TEXT("\"color\":{\"panel\":{\"normal\":\"#102030\"}},\"button\":{\"fill\":\"horn\"}")),
		TestPalette, TEXT("partial.json"));
	TestTrue(TEXT("loaded"), Partial->bFileLoaded);
	TestEqual(TEXT("the given variant is used"), Partial->Get(TEXT("color.panel"), false),
		FLinearColor(FColor(0x10, 0x20, 0x30)));
	TestEqual(TEXT("the missing variant keeps its default"), Partial->Get(TEXT("color.panel"), true),
		Defaults->Get(TEXT("color.panel"), true));
	TestEqual(TEXT("a missing field keeps its default"), Partial->Get(TEXT("color.text"), false),
		Defaults->Get(TEXT("color.text"), false));
	TestEqual(TEXT("a lone reference sets both variants"), Partial->Get(TEXT("button.fill"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("a missing group keeps its defaults"), Partial->Get(TEXT("meter.mana"), false),
		Defaults->Get(TEXT("meter.mana"), false));

	// A header from a newer schema loads the keys this build knows, says so, and only notes
	// the keys it predates.
	AddExpectedMessage(TEXT("Theme: newer.json is schema version 13"),
		ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: newer.json unknown key 'color.later' ignored"),
		ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: newer.json unknown group 'metric' ignored"),
		ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Newer = AcUiTheme::Resolve(
		TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":13,"
			"\"color\":{\"text\":\"#010203\",\"later\":\"#ffffff\"},\"metric\":{\"gap\":4}}"),
		FString(), TEXT("newer.json"));
	TestTrue(TEXT("a newer version loads"), Newer->bFileLoaded);
	TestEqual(TEXT("its file version is reported"), Newer->FileVersion, 13);
	TestEqual(TEXT("its known keys apply"), Newer->Get(TEXT("color.text"), false),
		FLinearColor(FColor(1, 2, 3)));
	return true;
}

// Schema version 3 (P3-04) adds control.placeholder and control.fieldEdge, version 4 (P3-08) the
// document group, version 5 (P3-20b) the slot group, version 6 (P3-27c) the chat group, version 7
// (#2409) the damage group, version 8 (#3225) document.selection, version 9 color.textHighlight (Chat's selection), and
// version 10 color.portal (the portal badges), and version 11 color.lifestone (the dungeon map's lifestones), and version 12 the window group (#7636). The shipped
// file is version 12; a version 1 to 11 file still loads whole,
// and the tokens it predates keep their built-in
// values without a warning.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeVersionsTest,
	"Mattekar.UI.Theme.OlderVersionsLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeVersionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("this build reads schema version 12"), AcUiTheme::SchemaVersion, 12);
	const TSharedRef<const FAcUiResolvedTheme> Shipped = AcUiTheme::LoadFromDisk();
	TestTrue(TEXT("the shipped theme loads"), Shipped->bFileLoaded);
	TestEqual(TEXT("as version 12"), Shipped->FileVersion, 12);
	TestEqual(TEXT("rejecting nothing"), Shipped->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Defaults = AcUiTheme::Resolve(FString(), FString(), TEXT("defaults"));
	const TCHAR* const Version3Tokens[] = {TEXT("control.placeholder"), TEXT("control.fieldEdge")};
	const TCHAR* const Version4Tokens[] = {TEXT("document.ground"), TEXT("document.ink"), TEXT("document.inkMuted"),
		TEXT("document.rule"), TEXT("document.link")};
	const TCHAR* const Version5Tokens[] = {TEXT("slot.keyline"), TEXT("slot.hoverWash"), TEXT("slot.acceptWash"),
		TEXT("slot.rejectScrim"), TEXT("slot.emptyEdge")};
	TArray<const TCHAR*> Version6Tokens;
	TArray<FString> ChatTokenNames;
	for (const FName Token : AcUiTheme::GetTokens())
	{
		if (Token.ToString().StartsWith(TEXT("chat.")))
		{
			ChatTokenNames.Add(Token.ToString());
		}
	}
	for (const FString& Name : ChatTokenNames)
	{
		Version6Tokens.Add(*Name);
	}
	TestEqual(TEXT("version 6 adds the chat group's 21 tokens"), Version6Tokens.Num(), 21);
	TArray<FString> DamageTokenNames;
	for (const FName Token : AcUiTheme::GetTokens())
	{
		if (Token.ToString().StartsWith(TEXT("damage.")))
		{
			DamageTokenNames.Add(Token.ToString());
		}
	}
	TArray<const TCHAR*> Version7Tokens;
	for (const FString& Name : DamageTokenNames)
	{
		Version7Tokens.Add(*Name);
	}
	TestEqual(TEXT("version 7 adds the damage group's 9 tokens"), Version7Tokens.Num(), 9);
	const TCHAR* const Version8Tokens[] = {TEXT("document.selection")};
	const TCHAR* const Version9Tokens[] = {TEXT("color.textHighlight")};
	const TCHAR* const Version10Tokens[] = {TEXT("color.portal")};
	const TCHAR* const Version11Tokens[] = {TEXT("color.lifestone")};
	for (const int32 Version : {1, 2, 3, 4, 5, 6, 7, 8, 9, 10})
	{
		TArray<const TCHAR*> NewTokens(Version11Tokens, UE_ARRAY_COUNT(Version11Tokens));
		if (Version < 10)
		{
			NewTokens.Append(Version10Tokens, UE_ARRAY_COUNT(Version10Tokens));
		}
		if (Version < 9)
		{
			NewTokens.Append(Version9Tokens, UE_ARRAY_COUNT(Version9Tokens));
		}
		if (Version < 8)
		{
			NewTokens.Append(Version8Tokens, UE_ARRAY_COUNT(Version8Tokens));
		}
		if (Version < 7)
		{
			NewTokens.Append(Version7Tokens);
		}
		if (Version < 6)
		{
			NewTokens.Append(Version6Tokens);
		}
		if (Version < 5)
		{
			NewTokens.Append(Version5Tokens, UE_ARRAY_COUNT(Version5Tokens));
		}
		if (Version < 4)
		{
			NewTokens.Append(Version4Tokens, UE_ARRAY_COUNT(Version4Tokens));
		}
		if (Version < 3)
		{
			NewTokens.Append(Version3Tokens, UE_ARRAY_COUNT(Version3Tokens));
		}
		const FString Label = FString::Printf(TEXT("v%d.json"), Version);
		const TSharedRef<const FAcUiResolvedTheme> Older = AcUiTheme::Resolve(FString::Printf(
			TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":%d,\"color\":{\"text\":\"#010203\"},"
				"\"control\":{\"fieldFill\":\"#102030\"}}"), Version), TestPalette, Label);
		TestTrue(FString::Printf(TEXT("a version %d file loads"), Version), Older->bFileLoaded);
		TestEqual(FString::Printf(TEXT("reported as version %d"), Version), Older->FileVersion, Version);
		TestEqual(FString::Printf(TEXT("version %d rejects nothing"), Version), Older->Rejected.Num(), 0);
		TestEqual(FString::Printf(TEXT("version %d keys apply"), Version), Older->Get(TEXT("control.fieldFill"), false),
			FLinearColor(FColor(0x10, 0x20, 0x30)));
		for (const TCHAR* Token : NewTokens)
		{
			for (const bool bHighContrast : {false, true})
			{
				TestEqual(FString::Printf(TEXT("version %d: %s keeps its built-in value"), Version, Token),
					Older->Get(Token, bHighContrast), Defaults->Get(Token, bHighContrast));
			}
		}
	}
	const TSharedRef<const FAcUiResolvedTheme> Current = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"control\":{\"placeholder\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"},"
			"\"fieldEdge\":\"fur_shade\"}")), TestPalette, TEXT("v3.json"));
	TestEqual(TEXT("a version 3 key sets its token"), Current->Get(TEXT("control.placeholder"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Current->Get(TEXT("control.placeholder"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("and a lone reference sets both"), Current->Get(TEXT("control.fieldEdge"), true),
		FLinearColor(FColor(0xd6, 0xc8, 0xa8)));
	const TSharedRef<const FAcUiResolvedTheme> Version4 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"document\":{\"ground\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"},\"link\":\"fur_shade\"}")),
		TestPalette, TEXT("v4.json"));
	TestEqual(TEXT("a version 4 key sets its token"), Version4->Get(TEXT("document.ground"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version4->Get(TEXT("document.ground"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("and a lone reference sets both"), Version4->Get(TEXT("document.link"), true),
		FLinearColor(FColor(0xd6, 0xc8, 0xa8)));
	const TSharedRef<const FAcUiResolvedTheme> Version5 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"slot\":{\"emptyEdge\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"},\"hoverWash\":\"fur_shade@0.2\"}")),
		TestPalette, TEXT("v5.json"));
	TestEqual(TEXT("a version 5 key sets its token"), Version5->Get(TEXT("slot.emptyEdge"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version5->Get(TEXT("slot.emptyEdge"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("and a lone reference with an alpha sets both"), Version5->Get(TEXT("slot.hoverWash"), true).A, 0.2f,
		0.001f);
	const TSharedRef<const FAcUiResolvedTheme> Version6 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"chat\":{\"tell\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"},\"combatIncoming\":\"fur_shade\"}")),
		TestPalette, TEXT("v6.json"));
	TestEqual(TEXT("a version 6 key sets its token"), Version6->Get(TEXT("chat.tell"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version6->Get(TEXT("chat.tell"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("and a lone reference sets both"), Version6->Get(TEXT("chat.combatIncoming"), true),
		FLinearColor(FColor(0xd6, 0xc8, 0xa8)));
	TestEqual(TEXT("a version 6 file rejects nothing"), Version6->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Version7 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"damage\":{\"fire\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"},\"unknown\":\"fur_shade\"}")),
		TestPalette, TEXT("v7.json"));
	TestEqual(TEXT("a version 7 key sets its token"), Version7->Get(TEXT("damage.fire"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version7->Get(TEXT("damage.fire"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("and a lone reference sets both"), Version7->Get(TEXT("damage.unknown"), true),
		FLinearColor(FColor(0xd6, 0xc8, 0xa8)));
	TestEqual(TEXT("a version 7 file rejects nothing"), Version7->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Version8 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"document\":{\"selection\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"}}")),
		TestPalette, TEXT("v8.json"));
	TestEqual(TEXT("a version 8 key sets its token"), Version8->Get(TEXT("document.selection"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version8->Get(TEXT("document.selection"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("a version 8 file rejects nothing"), Version8->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Version9 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"color\":{\"textHighlight\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"}}")),
		TestPalette, TEXT("v9.json"));
	TestEqual(TEXT("a version 9 key sets its token"), Version9->Get(TEXT("color.textHighlight"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version9->Get(TEXT("color.textHighlight"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("a version 9 file rejects nothing"), Version9->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Version10 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"color\":{\"portal\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"}}")),
		TestPalette, TEXT("v10.json"));
	TestEqual(TEXT("a version 10 key sets its token"), Version10->Get(TEXT("color.portal"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version10->Get(TEXT("color.portal"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("a version 10 file rejects nothing"), Version10->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Version11 = AcUiTheme::Resolve(ThemeDocument(
		TEXT("\"color\":{\"lifestone\":{\"normal\":\"#405060\",\"highContrast\":\"horn\"}}")),
		TestPalette, TEXT("v11.json"));
	TestEqual(TEXT("a version 11 key sets its token"), Version11->Get(TEXT("color.lifestone"), false),
		FLinearColor(FColor(0x40, 0x50, 0x60)));
	TestEqual(TEXT("in each variant"), Version11->Get(TEXT("color.lifestone"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	TestEqual(TEXT("a version 11 file rejects nothing"), Version11->Rejected.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeRejectionTest,
	"Mattekar.UI.Theme.RejectsPerField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeRejectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddExpectedMessage(TEXT("Theme: bad.json color.text (normal) 'nosuchname' rejected"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json color.text (highContrast) '#12345' rejected"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json color.accent (both) 'horn@1.5' rejected"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json color.lore (both)"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json unknown key 'color.nope' ignored"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: wrong.json is not a 'mattekar.ui.theme' document"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

	const TSharedRef<const FAcUiResolvedTheme> Defaults = AcUiTheme::Resolve(FString(), FString(), TEXT("defaults"));
	const TSharedRef<const FAcUiResolvedTheme> Bad = AcUiTheme::Resolve(ThemeDocument(TEXT(
		"\"color\":{"
		"\"text\":{\"normal\":\"nosuchname\",\"highContrast\":\"#12345\"},"
		"\"accent\":\"horn@1.5\","
		"\"lore\":42,"
		"\"info\":\"horn\","
		"\"warning\":{\"normal\":\"fur_shade@0.5\"},"
		"\"nope\":\"#ffffff\"}")), TestPalette, TEXT("C:/somewhere/bad.json"));
	TestTrue(TEXT("a file with bad fields still loads"), Bad->bFileLoaded);
	for (const TCHAR* Token : {TEXT("color.text"), TEXT("color.accent"), TEXT("color.lore")})
	{
		for (const bool bHighContrast : {false, true})
		{
			const FLinearColor Kept = Bad->Get(Token, bHighContrast);
			TestEqual(FString::Printf(TEXT("%s keeps its default"), Token), Kept,
				Defaults->Get(Token, bHighContrast));
			TestFalse(FString::Printf(TEXT("%s is not black"), Token),
				Kept.Equals(FLinearColor::Black, 0.001f));
		}
	}
	for (const TCHAR* Entry : {TEXT("color.text (normal)"), TEXT("color.text (highContrast)"),
		TEXT("color.accent (both)"), TEXT("color.lore (both)")})
	{
		TestTrue(FString::Printf(TEXT("'%s' is reported rejected"), Entry), Bad->Rejected.Contains(Entry));
	}
	TestEqual(TEXT("nothing else is rejected"), Bad->Rejected.Num(), 4);
	TestEqual(TEXT("a valid palette name applies beside the rejections"), Bad->Get(TEXT("color.info"), true),
		FLinearColor(FColor(0xc9, 0xa8, 0x6a)));
	FLinearColor ShadeHalf(FColor(0xd6, 0xc8, 0xa8));
	ShadeHalf.A = 0.5f;
	TestEqual(TEXT("a tint name with alpha applies"), Bad->Get(TEXT("color.warning"), false), ShadeHalf);

	const TSharedRef<const FAcUiResolvedTheme> Wrong = AcUiTheme::Resolve(
		TEXT("{\"schema\":\"something.else\",\"version\":1,\"color\":{\"text\":\"#000000\"}}"),
		FString(), TEXT("wrong.json"));
	TestFalse(TEXT("a wrong schema header rejects the file"), Wrong->bFileLoaded);
	TestEqual(TEXT("and every value is the default"), Wrong->Get(TEXT("color.text"), false),
		Defaults->Get(TEXT("color.text"), false));

	// The grammar, one reference at a time.
	TMap<FString, FColor> Palette;
	FString Error;
	TestTrue(TEXT("the test palette parses"), AcUiTheme::ParsePalette(TestPalette, Palette, Error));
	FLinearColor Out;
	FString Reason;
	for (const TCHAR* Malformed : {TEXT(""), TEXT("#12"), TEXT("#1234567"), TEXT("#gg0000"), TEXT("Horn"),
		TEXT("horn@"), TEXT("horn@-0.1"), TEXT("horn@1e-1"), TEXT("horn@0.5@0.5"), TEXT("@0.5"),
		TEXT(" horn")})
	{
		TestFalse(FString::Printf(TEXT("'%s' is rejected"), Malformed),
			AcUiTheme::ResolveReference(Malformed, Palette, Out, Reason));
	}
	for (const TCHAR* Good : {TEXT("#aabbcc"), TEXT("#AABBCC80"), TEXT("horn"), TEXT("fur_shade@1"),
		TEXT("#aabbcc@.25"), TEXT("#aabbcc@0")})
	{
		TestTrue(FString::Printf(TEXT("'%s' resolves"), Good),
			AcUiTheme::ResolveReference(Good, Palette, Out, Reason));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeSrgbOnceTest,
	"Mattekar.UI.Theme.SrgbConvertedOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeSrgbOnceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TMap<FString, FColor> Palette = {{TEXT("mid"), FColor(128, 128, 128)}};
	FLinearColor Out;
	FString Reason;
	// sRGB 128/255 is linear 0.2159. Unconverted it would be 0.502; converted twice, 0.038.
	TestTrue(TEXT("hex resolves"), AcUiTheme::ResolveReference(TEXT("#808080"), Palette, Out, Reason));
	TestEqual(TEXT("hex is converted once"), Out.R, 0.21586f, 0.0001f);
	TestTrue(TEXT("a name resolves"), AcUiTheme::ResolveReference(TEXT("mid"), Palette, Out, Reason));
	TestEqual(TEXT("a palette colour is converted once"), Out.G, 0.21586f, 0.0001f);
	TestTrue(TEXT("hex alpha resolves"), AcUiTheme::ResolveReference(TEXT("#80808080"), Palette, Out, Reason));
	TestEqual(TEXT("alpha is linear, never sRGB-converted"), Out.A, 128.0f / 255.0f, 0.0001f);
	TestTrue(TEXT("@alpha resolves"), AcUiTheme::ResolveReference(TEXT("#808080@0.35"), Palette, Out, Reason));
	TestEqual(TEXT("@alpha is taken as written"), Out.A, 0.35f);
	TestEqual(TEXT("@alpha leaves the colour alone"), Out.B, 0.21586f, 0.0001f);
	TestTrue(TEXT("white resolves"), AcUiTheme::ResolveReference(TEXT("#ffffff"), Palette, Out, Reason));
	TestEqual(TEXT("white is exactly 1"), Out, FLinearColor::White);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeReloadRepaintTest,
	"Mattekar.UI.Theme.ReloadRepaintsFromSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeReloadRepaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Original = AcUiTheme::GetShared();
	const bool bHighContrast = UMattekarPlayerSettings::Get()->GetHighContrastUi();
	const TSharedRef<const FAcUiResolvedTheme> ThemeA = AcUiTheme::Resolve(ThemeDocument(TEXT(
		"\"color\":{\"text\":{\"normal\":\"#102030\",\"highContrast\":\"#112233\"},"
		"\"warning\":{\"normal\":\"#503010\",\"highContrast\":\"#553311\"}}")), FString(), TEXT("a.json"));
	const TSharedRef<const FAcUiResolvedTheme> ThemeB = AcUiTheme::Resolve(ThemeDocument(TEXT(
		"\"color\":{\"text\":{\"normal\":\"#405060\",\"highContrast\":\"#445566\"},"
		"\"warning\":{\"normal\":\"#806040\",\"highContrast\":\"#886644\"}}")), FString(), TEXT("b.json"));
	AcUiTheme::Apply(ThemeA);

	// A legacy block, matched by RGB (at its own alpha), and a role-registered one.
	UTextBlock* Legacy = NewObject<UTextBlock>(GetTransientPackage());
	AcTextStyle::RegisterText(Legacy, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	Legacy->SetColorAndOpacity(FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Text, 0.5f)));
	UTextBlock* ByRole = NewObject<UTextBlock>(GetTransientPackage());
	AcTextStyle::RegisterTextColor(ByRole, AcTextStyle::EAcPaletteRole::Warning);
	TestEqual(TEXT("RegisterTextColor paints at once"), ByRole->GetColorAndOpacity().GetSpecifiedColor(),
		ThemeA->Get(TEXT("color.warning"), bHighContrast));

	// Old matching recomputed "previous" from the current palette, which after a reload is
	// already B, so the legacy block would never match; the snapshot of A does.
	AcUiTheme::Apply(ThemeB);
	FLinearColor ExpectedLegacy = ThemeB->Get(TEXT("color.text"), bHighContrast);
	ExpectedLegacy.A = 0.5f;
	TestEqual(TEXT("a legacy block repaints from the snapshot, keeping its alpha"),
		Legacy->GetColorAndOpacity().GetSpecifiedColor(), ExpectedLegacy);
	TestEqual(TEXT("a role-registered block repaints from its role"),
		ByRole->GetColorAndOpacity().GetSpecifiedColor(), ThemeB->Get(TEXT("color.warning"), bHighContrast));

	AcUiTheme::Apply(Original);
	TestEqual(TEXT("restoring the theme repaints back"), ByRole->GetColorAndOpacity().GetSpecifiedColor(),
		Original->Get(TEXT("color.warning"), bHighContrast));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeControlTokensTest,
	"Mattekar.UI.Theme.ControlsPaintTheirTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeControlTokensTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Give every button and control token its own colour, so a styler reading the wrong
	// token, or a misspelt one (magenta), shows up as a mismatch.
	FString Button;
	FString Control;
	int32 Index = 0;
	for (const FName& Token : AcUiTheme::GetTokens())
	{
		FString Group;
		FString Field;
		Token.ToString().Split(TEXT("."), &Group, &Field);
		if (Group != TEXT("button") && Group != TEXT("control"))
		{
			continue;
		}
		++Index;
		FString& Body = Group == TEXT("button") ? Button : Control;
		Body += FString::Printf(TEXT("%s\"%s\":\"#%02x%02x%02x\""), Body.IsEmpty() ? TEXT("") : TEXT(","),
			*Field, 16 + Index * 5, 200 - Index * 3, 40 + Index * 4);
	}
	const TSharedRef<const FAcUiResolvedTheme> Distinct = AcUiTheme::Resolve(ThemeDocument(
		FString::Printf(TEXT("\"button\":{%s},\"control\":{%s}"), *Button, *Control)), FString(),
		TEXT("distinct.json"));
	TestEqual(TEXT("the distinct theme rejects nothing"), Distinct->Rejected.Num(), 0);
	const TSharedRef<const FAcUiResolvedTheme> Original = AcUiTheme::GetShared();
	const bool bHighContrast = UMattekarPlayerSettings::Get()->GetHighContrastUi();
	AcUiTheme::Apply(Distinct);
	auto Expect = [this, &Distinct, bHighContrast](const TCHAR* What, const FSlateColor& Actual, const TCHAR* Token)
	{
		TestEqual(FString::Printf(TEXT("%s paints %s"), What, Token), Actual.GetSpecifiedColor(),
			Distinct->Get(Token, bHighContrast));
	};

	// The kit's buttons' tokens are Mattekar.UI.Kit.Button's; the pre-world's town markers keep this focus tint.
	UButton* Focused = NewObject<UButton>(GetTransientPackage());
	AcTextStyle::ApplyFocus(Focused, true);
	Expect(TEXT("a focused button"), FSlateColor(Focused->GetColorAndOpacity()), TEXT("button.focusTint"));

	// The pre-world's roster rows are the kit's selectable plate (ADR 0046 P3-29).
	UButton* Row = NewObject<UButton>(GetTransientPackage());
	AcTextStyle::StyleRosterRow(Row, false, false);
	Expect(TEXT("a roster row"), Row->GetStyle().Normal.TintColor, TEXT("color.panelRaised"));
	Expect(TEXT("a disabled roster row keeps its plate"), Row->GetStyle().Disabled.TintColor, TEXT("color.panelRaised"));
	AcTextStyle::StyleRosterRow(Row, true, false);
	Expect(TEXT("a selected roster row"), Row->GetStyle().Normal.TintColor, TEXT("color.selection"));
	Expect(TEXT("a selected roster row's edge"), Row->GetStyle().Normal.OutlineSettings.Color, TEXT("color.selectionEdge"));
	AcTextStyle::StyleRosterRow(Row, false, true);
	Expect(TEXT("an unavailable roster row"), Row->GetStyle().Normal.TintColor, TEXT("color.panelRaised"));

	// The kit's slider and check box (#2397: Settings' rows) paint from the control tokens.
	const FSliderStyle Slider = AcUiKitStyle::MakeSliderStyle(AcUiKitStyle::ResolveSlider(bHighContrast));
	Expect(TEXT("a slider"), Slider.NormalBarImage.TintColor, TEXT("control.trackFill"));
	Expect(TEXT("a disabled slider"), Slider.DisabledBarImage.TintColor, TEXT("control.trackDisabledFill"));
	Expect(TEXT("a slider thumb's edge"), Slider.NormalThumbImage.OutlineSettings.Color, TEXT("control.markEdge"));

	const FCheckBoxStyle Check = AcUiKitStyle::MakeCheckBoxStyle(AcUiKitStyle::ResolveCheckBox(bHighContrast));
	Expect(TEXT("a check box"), Check.BackgroundImage.TintColor, TEXT("control.checkFill"));
	Expect(TEXT("a hovered check box"), Check.BackgroundHoveredImage.TintColor, TEXT("control.checkHoverFill"));
	Expect(TEXT("a checked box's mark"), Check.CheckedImage.TintColor, TEXT("control.markEdge"));

	UEditableTextBox* Field = NewObject<UEditableTextBox>(GetTransientPackage());
	AcTextStyle::StyleTextBox(Field);
	Expect(TEXT("a text field"), Field->WidgetStyle.BackgroundImageNormal.TintColor, TEXT("control.fieldFill"));

	AcUiTheme::Apply(Original);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeLibraryTest,
	"Mattekar.UI.Theme.Library",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeLibraryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FLinearColor Magenta(1.0f, 0.0f, 1.0f, 1.0f);
	TestEqual(TEXT("schema version"), UAcUiThemeLibrary::GetThemeSchemaVersion(), 12);
	TestEqual(TEXT("a token resolves as AcTextStyle paints it"),
		UAcUiThemeLibrary::GetThemeColor(TEXT("color.text"), Magenta), AcTextStyle::Text());
	TestEqual(TEXT("a meter token resolves"),
		UAcUiThemeLibrary::GetThemeColor(TEXT("meter.health"), Magenta), AcTextStyle::VitalHealth());

	// A fresh unknown token each run: the library warns once per token per session.
	const FName Unknown(*FString::Printf(TEXT("color.none%s"), *FGuid::NewGuid().ToString()));
	AddExpectedMessage(FString::Printf(TEXT("Theme: no token '%s'"), *Unknown.ToString()),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestEqual(TEXT("an unknown token returns the fallback"),
		UAcUiThemeLibrary::GetThemeColor(Unknown, Magenta), Magenta);
	TestEqual(TEXT("and warns only once"), UAcUiThemeLibrary::GetThemeColor(Unknown, Magenta), Magenta);
	TestNull(TEXT("a field without its group is unknown"), AcUiTheme::Get().Find(TEXT("panel"), false));

	const TArray<FName>& Tokens = AcUiTheme::GetTokens();
	for (const TCHAR* Token : {TEXT("color.panel"), TEXT("color.scrim"), TEXT("meter.health"),
		TEXT("button.rowFill"), TEXT("control.markEdge"), TEXT("control.placeholder"), TEXT("control.fieldEdge")})
	{
		TestTrue(FString::Printf(TEXT("%s is a token"), Token), Tokens.Contains(FName(Token)));
	}
	for (const FName& Token : Tokens)
	{
		TestNotNull(FString::Printf(TEXT("%s resolves"), *Token.ToString()), AcUiTheme::Get().Find(Token, false));
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemePanelOpacityTest,
	"Mattekar.UI.Theme.PanelOpacityOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemePanelOpacityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
	if (!TestNotNull(TEXT("ac.Ui.PanelOpacity exists"), Variable))
	{
		return false;
	}
	const float PlayerValue = Variable->GetFloat();
	ON_SCOPE_EXIT
	{
		Variable->Set(PlayerValue, ECVF_SetByConsole);
	};
	Variable->Set(-1.0f, ECVF_SetByConsole);
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	const bool bHighContrast = UMattekarPlayerSettings::Get()->GetHighContrastUi();
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UBorder* Frame = AcTextStyle::MakePanel(Tree, TEXT("PanelOpacityProbe"), AcTextStyle::Panel(), FMargin(0.0f));
	auto FrameFill = [Frame]() { return Frame->Background.TintColor.GetSpecifiedColor(); };
	TestEqual(TEXT("unset: a framed panel keeps the theme's alpha"), FrameFill().A,
		Theme->Get(TEXT("color.panel"), bHighContrast).A);

	Variable->Set(1.0f, ECVF_SetByConsole);
	for (const bool bVariant : {false, true})
	{
		FLinearColor Expected = Theme->Get(TEXT("color.panel"), bVariant);
		Expected.A = 1.0f;
		TestEqual(FString::Printf(TEXT("1.0 makes the panel opaque in %s, colour kept"),
			bVariant ? TEXT("highContrast") : TEXT("normal")), AcUiTheme::Get().Get(TEXT("color.panel"), bVariant), Expected);
		TestEqual(TEXT("and no other token moves"), AcUiTheme::Get().Get(TEXT("color.panelRaised"), bVariant),
			Theme->Get(TEXT("color.panelRaised"), bVariant));
	}
	TestEqual(TEXT("an open framed panel repaints at once"), FrameFill().A, 1.0f);

	Variable->Set(0.5f, ECVF_SetByConsole);
	TestEqual(TEXT("a new value repaints again"), FrameFill().A, 0.5f);
	AcUiTheme::Reload();
	TestEqual(TEXT("a theme reload keeps the override"), AcUiTheme::Get().Get(TEXT("color.panel"), false).A, 0.5f);

	// Re-applying the overridden snapshot, as a test restoring GetShared() does, then clearing
	// the variable still restores the theme's own alpha.
	AcUiTheme::Apply(AcUiTheme::GetShared());
	Variable->Set(-1.0f, ECVF_SetByConsole);
	TestEqual(TEXT("clearing it restores the theme's alpha"), AcUiTheme::Get().Get(TEXT("color.panel"), false).A,
		Theme->Get(TEXT("color.panel"), false).A);
	TestEqual(TEXT("and repaints the open panel"), FrameFill().A, Theme->Get(TEXT("color.panel"), bHighContrast).A);
	return true;
}

// #7636: each interface theme reads its style document over the shipped theme. Mattekar reads none (every
// window's accent is color.accent's horn); Colorful gives each window its own accent and a brighter green; Classic
// reads its own palette. The shipped theme's values are unchanged by the switch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeStyleTest,
	"Mattekar.UI.Theme.StyleSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeStyleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	const TSharedRef<const FAcUiResolvedTheme> Colorful = AcUiTheme::LoadFromDisk(EAcUiStyle::Colorful);
	const TSharedRef<const FAcUiResolvedTheme> Classic = AcUiTheme::LoadFromDisk(EAcUiStyle::Classic);
	TestEqual(TEXT("Mattekar's window accents are its horn"), Mattekar->Get(TEXT("window.magic"), false),
		Mattekar->Get(TEXT("color.accent"), false));
	TestNotEqual(TEXT("Colorful gives Magic its own accent"), Colorful->Get(TEXT("window.magic"), false),
		Colorful->Get(TEXT("window.inventory"), false));
	TestNotEqual(TEXT("and a brighter green for a buffed value"), Colorful->Get(TEXT("color.positive"), false),
		Mattekar->Get(TEXT("color.positive"), false));
	TestEqual(TEXT("keeping the rest of the shipped theme"), Colorful->Get(TEXT("color.panel"), false),
		Mattekar->Get(TEXT("color.panel"), false));
	TestNotEqual(TEXT("Classic reads its own palette"), Classic->Get(TEXT("color.accent"), false),
		Mattekar->Get(TEXT("color.accent"), false));
	TestEqual(TEXT("no style file rejects a value"), Colorful->Rejected.Num() + Classic->Rejected.Num(), 0);
	TestEqual(TEXT("the file version stays the shipped file's"), Classic->FileVersion, Mattekar->FileVersion);
	return true;
}

// #7636: the theme in effect follows the session override (the picker's preview) over the player's setting, repaints
// at once, and a Settings apply ends the override.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeStyleOverrideTest,
	"Mattekar.UI.Theme.StyleOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeStyleOverrideTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const EAcUiStyle SavedBefore = Settings->GetUiStyle();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(TOptional<EAcUiStyle>());
		UMattekarPlayerSettings::Get()->SetUiStyle(SavedBefore);
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		AcUiTheme::Reload();
	};
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	Settings->SetUiStyle(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	const FLinearColor MattekarPositive = AcUiTheme::Get().Get(TEXT("color.positive"), false);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Colorful);
	TestEqual(TEXT("the preview is the theme in effect"), AcUiTheme::GetStyle(), EAcUiStyle::Colorful);
	TestNotEqual(TEXT("and its colours are applied at once"), AcUiTheme::Get().Get(TEXT("color.positive"), false),
		MattekarPositive);
	TestEqual(TEXT("the saved theme is untouched"), Settings->GetUiStyle(), EAcUiStyle::Mattekar);
	AcUiPresentation::ApplyPlayerSettings([Settings]() { Settings->SetUiStyle(EAcUiStyle::Classic); });
	TestFalse(TEXT("an apply ends the preview"), AcUiPresentation::GetUiStyleOverride().IsSet());
	TestEqual(TEXT("and the applied theme is in effect"), AcUiTheme::GetStyle(), EAcUiStyle::Classic);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

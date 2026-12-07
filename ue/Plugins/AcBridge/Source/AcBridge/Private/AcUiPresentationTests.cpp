#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcUiCommand.h"
#include "AcUiPresentation.h"
#include "AcUiThemeLibrary.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/TextBlock.h"
#include "Dom/JsonObject.h"
#include "Engine/UserInterfaceSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3: the session override of High Contrast and Text Scale that the UI tooling sets for
// captures. Painters read the effective value; the player's saved setting never changes, and a
// Settings apply or the end of play hands presentation back to the player.

namespace
{
	/** Restore the player's contrast and Text Scale, and drop any override, after a test. */
	struct FScopedPresentation
	{
		UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
		bool bHighContrast = Settings->GetHighContrastUi();
		float TextScale = Settings->GetTextScale();

		FScopedPresentation(bool bPlayerHighContrast, float PlayerTextScale)
		{
			AcUiPresentation::ApplyPlayerSettings([this, bPlayerHighContrast, PlayerTextScale]()
				{
					Settings->SetHighContrastUi(bPlayerHighContrast);
					Settings->SetTextScale(PlayerTextScale);
				});
		}
		~FScopedPresentation()
		{
			AcUiPresentation::ApplyPlayerSettings([this]()
				{
					Settings->SetHighContrastUi(bHighContrast);
					Settings->SetTextScale(TextScale);
				});
		}
	};

	FLinearColor TextColor(bool bHighContrast)
	{
		return AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, bHighContrast);
	}

	bool SameRgb(const FLinearColor& A, const FLinearColor& B)
	{
		return FMath::IsNearlyEqual(A.R, B.R, 0.001f) && FMath::IsNearlyEqual(A.G, B.G, 0.001f) &&
			FMath::IsNearlyEqual(A.B, B.B, 0.001f);
	}

	TSharedPtr<FJsonObject> RunUiLine(UWorld& World, const TCHAR* Line, FString& OutError)
	{
		TArray<FString> Tokens;
		FString(Line).ParseIntoArrayWS(Tokens);
		FJsonObject Params;
		AcUiCommand::FUiActionResult Result;
		if (!AcUiCommand::ParseConsoleArgs(Tokens, Params) || !AcUiCommand::Execute(World, Params, Result, OutError))
		{
			return nullptr;
		}
		return Result.Json;
	}
}

// A contrast override repaints registered text and theme reads, and never reaches the saved
// setting or the Settings model.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPresentationSessionContrastTest,
	"Mattekar.UI.Presentation.SessionContrastPaintsWithoutPersisting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPresentationSessionContrastTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FScopedPresentation Scope(false, 1.0f);
	if (!TestFalse(TEXT("the text colour differs between the two variants"), SameRgb(TextColor(false), TextColor(true))))
	{
		return false;
	}
	UTextBlock* Block = NewObject<UTextBlock>();
	AcTextStyle::RegisterTextColor(Block, AcTextStyle::EAcPaletteRole::Text);
	TestTrue(TEXT("the block starts in the normal variant"),
		SameRgb(Block->GetColorAndOpacity().GetSpecifiedColor(), TextColor(false)));

	AcUiPresentation::SetHighContrastOverride(true);
	TestTrue(TEXT("the override is in effect"), AcUiPresentation::IsHighContrast());
	TestTrue(TEXT("the registered block repainted to high contrast"),
		SameRgb(Block->GetColorAndOpacity().GetSpecifiedColor(), TextColor(true)));
	TestTrue(TEXT("a Blueprint theme read follows the override"),
		SameRgb(UAcUiThemeLibrary::GetThemeColor(TEXT("color.text"), FLinearColor::Black), TextColor(true)));
	TestFalse(TEXT("the player's saved setting is unchanged"), Scope.Settings->GetHighContrastUi());
	TestFalse(TEXT("the Settings model still reads the saved setting"),
		FMattekarLocalSettingsValues::FromSettings(*Scope.Settings).bHighContrastUi);

	AcUiPresentation::SetHighContrastOverride(TOptional<bool>());
	TestFalse(TEXT("value=player hands contrast back"), AcUiPresentation::IsHighContrast());
	TestTrue(TEXT("and the block repaints to normal"),
		SameRgb(Block->GetColorAndOpacity().GetSpecifiedColor(), TextColor(false)));
	return true;
}

// The bug the snapshot prevents: with the override high and the saved setting normal, an apply
// that leaves the saved setting normal must still repaint the screen back to normal.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPresentationSettingsApplyTest,
	"Mattekar.UI.Presentation.SettingsApplyWhileOverriddenShowsPlayerVariant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPresentationSettingsApplyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FScopedPresentation Scope(false, 1.0f);
	UTextBlock* Block = NewObject<UTextBlock>();
	AcTextStyle::RegisterTextColor(Block, AcTextStyle::EAcPaletteRole::Text);
	AcUiPresentation::SetHighContrastOverride(true);
	AcUiPresentation::SetTextScaleOverride(1.25f);

	AcUiPresentation::ApplyPlayerSettings([&Scope]()
		{
			Scope.Settings->SetHighContrastUi(false);
			Scope.Settings->SetTextScale(1.0f);
		});
	TestFalse(TEXT("the apply ended the contrast override"), AcUiPresentation::GetHighContrastOverride().IsSet());
	TestFalse(TEXT("and the Text Scale override"), AcUiPresentation::GetTextScaleOverride().IsSet());
	TestFalse(TEXT("the player's variant is in effect"), AcUiPresentation::IsHighContrast());
	TestTrue(TEXT("the block repainted to the player's variant"),
		SameRgb(Block->GetColorAndOpacity().GetSpecifiedColor(), TextColor(false)));
	TestEqual(TEXT("the player's Text Scale is in effect"), AcUiPresentation::GetTextScale(), 1.0f);
	return true;
}

// A Text Scale override rescales registered text within the Settings range, and value=player
// returns to the saved scale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPresentationTextScaleTest,
	"Mattekar.UI.Presentation.SessionTextScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPresentationTextScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTextStyle::EAcTextRole;
	using AcTextStyle::EAcTextSurface;
	FScopedPresentation Scope(false, 1.0f);
	UTextBlock* Block = NewObject<UTextBlock>();
	AcTextStyle::RegisterText(Block, EAcTextRole::Body, EAcTextSurface::Hud);
	const float BaseSize = Block->GetFont().Size;
	if (!TestTrue(TEXT("the body text has a size"), BaseSize > 0.0f))
	{
		return false;
	}

	AcUiPresentation::SetTextScaleOverride(1.5f);
	TestEqual(TEXT("the override is in effect"), AcUiPresentation::GetTextScale(), 1.5f);
	TestEqual(TEXT("the registered text grew by the scale"), Block->GetFont().Size, BaseSize * 1.5f, 0.01f);
	TestEqual(TEXT("the player's saved scale is unchanged"), Scope.Settings->GetTextScale(), 1.0f);

	AcUiPresentation::SetTextScaleOverride(3.0f);
	TestEqual(TEXT("an override outside the Settings range is clamped"), AcUiPresentation::GetTextScale(),
		FMattekarLocalSettingsValues::MaxTextScale);

	AcUiPresentation::SetTextScaleOverride(TOptional<float>());
	TestEqual(TEXT("value=player returns to the saved scale"), AcUiPresentation::GetTextScale(), 1.0f);
	TestEqual(TEXT("and the text returns to its size"), Block->GetFont().Size, BaseSize, 0.01f);
	return true;
}

// The override lasts one play session: the window manager's shutdown ends it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPresentationTeardownTest,
	"Mattekar.UI.Presentation.ClearedOnWorldTeardown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPresentationTeardownTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FScopedPresentation Scope(false, 1.0f);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	AcUiPresentation::SetHighContrastOverride(true);
	AcUiPresentation::SetTextScaleOverride(1.5f);
	WindowManager->Deinitialize();
	TestFalse(TEXT("contrast is the player's again"), AcUiPresentation::GetHighContrastOverride().IsSet());
	TestFalse(TEXT("so is Text Scale"), AcUiPresentation::GetTextScaleOverride().IsSet());
	TestFalse(TEXT("the player's normal contrast is in effect"), AcUiPresentation::IsHighContrast());
	return true;
}

// The tool ops: ac.Ui theme contrast|text_scale set the override and report it; bad values are
// refused and change nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPresentationThemeOpsTest,
	"Mattekar.UI.Presentation.ThemeOps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPresentationThemeOpsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FScopedPresentation Scope(false, 1.0f);
	FHudLayoutTestViewport Viewport;
	if (!TestNotNull(TEXT("the test world exists"), Viewport.World))
	{
		return false;
	}
	UWorld& World = *Viewport.World;
	FString Error;

	TSharedPtr<FJsonObject> Json = RunUiLine(World, TEXT("theme contrast high"), Error);
	if (!TestTrue(FString::Printf(TEXT("theme contrast high runs (%s)"), *Error), Json.IsValid()))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* Presentation = nullptr;
	TestTrue(TEXT("it reports the presentation"), Json->TryGetObjectField(TEXT("presentation"), Presentation));
	bool bHighContrast = false;
	TestTrue(TEXT("with high contrast in effect"),
		Presentation != nullptr && (*Presentation)->TryGetBoolField(TEXT("high_contrast"), bHighContrast) && bHighContrast);
	const TSharedPtr<FJsonObject>* Player = nullptr;
	bool bPlayerHighContrast = true;
	TestTrue(TEXT("and the player's own setting still normal"),
		Presentation != nullptr && (*Presentation)->TryGetObjectField(TEXT("player"), Player) &&
		(*Player)->TryGetBoolField(TEXT("high_contrast"), bPlayerHighContrast) && !bPlayerHighContrast);
	TestFalse(TEXT("the override op carries no token dump"), Json->HasField(TEXT("tokens")));

	Json = RunUiLine(World, TEXT("theme text_scale 1.25"), Error);
	TestTrue(FString::Printf(TEXT("theme text_scale 1.25 runs (%s)"), *Error), Json.IsValid());
	TestEqual(TEXT("the scale override is in effect"), AcUiPresentation::GetTextScale(), 1.25f);

	for (const TCHAR* Refused : {TEXT("theme contrast bright"), TEXT("theme text_scale 2"),
		TEXT("theme text_scale big"), TEXT("theme contrast"), TEXT("theme dump value=high")})
	{
		Error.Reset();
		TestFalse(FString::Printf(TEXT("'%s' is refused"), Refused), RunUiLine(World, Refused, Error).IsValid());
		TestFalse(FString::Printf(TEXT("'%s' says why"), Refused), Error.IsEmpty());
	}
	TestTrue(TEXT("the refusals left contrast overridden"), AcUiPresentation::IsHighContrast());
	TestEqual(TEXT("and the scale"), AcUiPresentation::GetTextScale(), 1.25f);

	TestTrue(TEXT("theme contrast player runs"), RunUiLine(World, TEXT("theme contrast player"), Error).IsValid());
	TestTrue(TEXT("theme text_scale player runs"), RunUiLine(World, TEXT("theme text_scale player"), Error).IsValid());
	TestFalse(TEXT("contrast is the player's"), AcUiPresentation::GetHighContrastOverride().IsSet());
	TestFalse(TEXT("so is the scale"), AcUiPresentation::GetTextScaleOverride().IsSet());
	return true;
}

// ADR 0046 P3-17a: ac.Ui theme ui_scale sets the game layer's UI Scale for this session in memory
// only; the player's saved UI Scale never changes, and value=player, a Settings apply or the end of
// play puts back the scale that was in effect before it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPresentationSessionUiScaleTest,
	"Mattekar.UI.Presentation.SessionUiScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPresentationSessionUiScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UUserInterfaceSettings* Interface = GetMutableDefault<UUserInterfaceSettings>();
	const float Before = Interface->ApplicationScale;
	const float PlayerUiScale = UMattekarPlayerSettings::Get()->GetUiScale();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiScaleOverride(TOptional<float>());
		Interface->ApplicationScale = Before;
	};
	FHudLayoutTestViewport Viewport;
	FString Error;
	TSharedPtr<FJsonObject> Json = RunUiLine(*Viewport.World, TEXT("theme ui_scale 1.25"), Error);
	if (!TestTrue(FString::Printf(TEXT("theme ui_scale 1.25 runs (%s)"), *Error), Json.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("the game layer's scale is 1.25"), Interface->ApplicationScale, 1.25f);
	const TSharedPtr<FJsonObject>* Presentation = nullptr;
	const TSharedPtr<FJsonObject>* Override = nullptr;
	double Reported = 0.0;
	TestTrue(TEXT("it reports the session override"), Json->TryGetObjectField(TEXT("presentation"), Presentation) &&
		(*Presentation)->TryGetObjectField(TEXT("session_override"), Override) &&
		(*Override)->TryGetNumberField(TEXT("ui_scale"), Reported) && FMath::IsNearlyEqual(Reported, 1.25));
	TestEqual(TEXT("the player's saved UI Scale is untouched"), UMattekarPlayerSettings::Get()->GetUiScale(), PlayerUiScale);
	for (const TCHAR* Refused : {TEXT("theme ui_scale 2"), TEXT("theme ui_scale 0.5"), TEXT("theme ui_scale big")})
	{
		Error.Reset();
		TestFalse(FString::Printf(TEXT("'%s' is refused"), Refused), RunUiLine(*Viewport.World, Refused, Error).IsValid());
	}
	TestEqual(TEXT("the refusals changed nothing"), Interface->ApplicationScale, 1.25f);
	TestTrue(TEXT("theme ui_scale 1.5 runs"), RunUiLine(*Viewport.World, TEXT("theme ui_scale 1.5"), Error).IsValid());
	TestTrue(TEXT("theme ui_scale player runs"), RunUiLine(*Viewport.World, TEXT("theme ui_scale player"), Error).IsValid());
	TestEqual(TEXT("the scale in effect before is back"), Interface->ApplicationScale, Before);
	TestFalse(TEXT("with no override"), AcUiPresentation::GetUiScaleOverride().IsSet());
	// The end of play ends it too.
	AcUiPresentation::SetUiScaleOverride(0.75f);
	NewObject<UAcUiWindowManager>()->Deinitialize();
	TestEqual(TEXT("the window manager's shutdown puts it back"), Interface->ApplicationScale, Before);
	TestFalse(TEXT("and drops the override"), AcUiPresentation::GetUiScaleOverride().IsSet());
	return true;
}

#endif

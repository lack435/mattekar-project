#include "AcUiClassicArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewDatSource.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatOverlay.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "../../AcClientCoreTests/DatTestFile.h"

// #7636: in Classic the kit's controls draw retail's own control art from the player's DATs; every other theme, and
// Classic without the DATs, keeps the kit's drawing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiClassicControlArtTest,
	"Mattekar.UI.Theme.ClassicControlArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiClassicControlArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiClassicArt::EControlState;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
	};
	const auto IsRetail = [](const FSlateBrush& Brush) { return Brush.GetResourceObject() != nullptr; };

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	TestNull(TEXT("outside Classic there is no retail button"), AcUiClassicArt::FindBarButton(EControlState::Normal, false));
	const FButtonStyle Kit = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, false), EAcUiButtonRole::Secondary);
	TestFalse(TEXT("so a button keeps the kit's plate"), IsRetail(Kit.Normal));
	TestEqual(TEXT("and a scroll bar the kit's width"), AcUiKitStyle::ScrollBarThickness(),
		AcUiKitMetrics::ListScrollBarThickness);

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	if (!AcUiClassicArt::FindBarButton(EControlState::Normal, false))
	{
		AddWarning(TEXT("No retail DATs here: the Classic control art is skipped"));
		TestEqual(TEXT("without them a scroll bar keeps the kit's width"), AcUiKitStyle::ScrollBarThickness(),
			AcUiKitMetrics::ListScrollBarThickness);
		return true;
	}
	const FButtonStyle Bar = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, false), EAcUiButtonRole::Secondary);
	TestTrue(TEXT("Classic draws a button on retail's bar"), IsRetail(Bar.Normal) && IsRetail(Bar.Pressed));
	TestNotEqual(TEXT("pressed is its own image"), Bar.Pressed.GetResourceObject(), Bar.Normal.GetResourceObject());
	const FButtonStyle Toggled = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Compact, false, true), EAcUiButtonRole::Compact);
	TestEqual(TEXT("an active toggle rests pressed"), Toggled.Normal.GetResourceObject(),
		Toggled.Pressed.GetResourceObject());
	const FButtonStyle Destructive = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Destructive, false), EAcUiButtonRole::Destructive);
	TestNotEqual(TEXT("a destructive button is the red bar"), Destructive.Normal.GetResourceObject(),
		Bar.Normal.GetResourceObject());
	const FButtonStyle Ghost = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Ghost, false), EAcUiButtonRole::Ghost);
	TestFalse(TEXT("a plateless role stays plateless"), IsRetail(Ghost.Normal));

	TestNotEqual(TEXT("the open tab differs from a closed one"),
		AcUiKitStyle::MakeSegmentStyle(AcUiKitStyle::ResolveSegments(false), true).Normal.GetResourceObject(),
		AcUiKitStyle::MakeSegmentStyle(AcUiKitStyle::ResolveSegments(false), false).Normal.GetResourceObject());

	const FScrollBarStyle Scroll = AcUiKitStyle::MakeScrollBarStyle(false);
	TestTrue(TEXT("the scroll bar is retail's"), IsRetail(Scroll.NormalThumbImage) &&
		IsRetail(Scroll.VerticalBackgroundImage));
	TestTrue(TEXT("at its own width"), AcUiKitStyle::ScrollBarThickness() > AcUiKitMetrics::ListScrollBarThickness);
	TestEqual(TEXT("a document's bar keeps the kit's"), AcUiKitStyle::ScrollBarThickness(EAcUiSurface::Vellum),
		AcUiKitMetrics::ListScrollBarThickness);

	FButtonStyle Selected;
	AcUiKitStyle::ApplyListRowPlates(AcUiKitStyle::ResolveListRow(true, false), Selected);
	TestTrue(TEXT("a selected row lies on retail's selection"), IsRetail(Selected.Normal));
	FButtonStyle Idle;
	AcUiKitStyle::ApplyListRowPlates(AcUiKitStyle::ResolveListRow(false, false), Idle);
	TestEqual(TEXT("an idle row has no plate"), Idle.Normal.DrawAs, ESlateBrushDrawType::NoDrawType);

	const FCheckBoxStyle Check = AcUiKitStyle::MakeCheckBoxStyle(AcUiKitStyle::ResolveCheckBox(false));
	TestTrue(TEXT("a check box is retail's, checked and not"), IsRetail(Check.CheckedImage) &&
		IsRetail(Check.UncheckedImage) && Check.CheckedImage.GetResourceObject() != Check.UncheckedImage.GetResourceObject());
	return true;
}

// #7636: the radar takes the theme's art in Classic only: the authored disc, ring and blank plaques, and with
// ac.Ui.ClassicArt 0 retail's radar (its disc carrying the ring, its tokens their letters).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiClassicRadarArtTest,
	"Mattekar.UI.Theme.ClassicRadarArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiClassicRadarArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	IConsoleVariable* ClassicArt = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.ClassicArt"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	const int32 ClassicArtBefore = ClassicArt ? ClassicArt->GetInt() : 1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		if (ClassicArt)
		{
			ClassicArt->Set(ClassicArtBefore, ECVF_SetByConsole);
		}
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
	};

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	TestNull(TEXT("outside Classic the radar keeps its own drawing"), AcUiClassicArt::FindRadarArt());

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	if (ClassicArt)
	{
		ClassicArt->Set(1, ECVF_SetByConsole);
	}
	const AcUiClassicArt::FRadarArt* Authored = AcUiClassicArt::FindRadarArt();
	if (TestNotNull(TEXT("Classic draws the radar in the authored kit"), Authored))
	{
		TestNotNull(TEXT("its ring is drawn over the disc"), Authored->Ring);
		TestFalse(TEXT("its plaques are blank, for the radar to letter"), Authored->bLetteredPlaques);
		TestNotNull(TEXT("its coordinates stand on a plate"), Authored->CoordinatesPlate);
	}

	if (ClassicArt)
	{
		ClassicArt->Set(0, ECVF_SetByConsole);
	}
	const AcUiClassicArt::FRadarArt* Retail = AcUiClassicArt::FindRadarArt();
	if (!Retail)
	{
		AddWarning(TEXT("No retail DATs here: the retail radar art is skipped"));
		return true;
	}
	TestNull(TEXT("retail's disc carries its own ring"), Retail->Ring);
	TestTrue(TEXT("retail's tokens carry their letters"), Retail->bLetteredPlaques);
	TestNotEqual(TEXT("each token is its own image"), Retail->Plaques[0], Retail->Plaques[1]);
	return true;
}

// MATTEKAR-10: a server's own skill table (Dark Destiny re-adds retail's retired weapon skills) names skills retail's
// table lacks; the Character window draws their icon from the native session's own DATs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSessionSkillIconTest,
	"Mattekar.UI.Theme.SessionSkillIcon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSessionSkillIconTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (AcCore::IsDatOverlayActive())
	{
		// A native DAT opens through the live server's overlay, whose records would replace the fixture's.
		AddWarning(TEXT("A native session's DAT overlay is active: the session skill icon check is skipped"));
		return true;
	}
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };
	if (!TestTrue(TEXT("create the session DAT directory"), Files.MakeDirectory(*Root, true)))
	{
		return false;
	}
	// A skill id past any retail table's, and its icon (2 x 2, opaque green so the black key keeps it).
	constexpr uint32 ServerSkill = 0x7E;
	constexpr uint32 IconId = 0x06FF0001;
	constexpr uint32 Pixel = 0xFF00FF00;
	std::vector<uint8> SkillTable;
	AcCoreTest::AppendWords(SkillTable, {AcCore::CharacterSkillTableDatId, 1, ServerSkill});
	SkillTable.insert(SkillTable.end(), 8, 0); // Empty description and name (packed, each padded to a word).
	AcCoreTest::AppendWords(SkillTable, {IconId, 4, 8, 1, 1, 1, 0, 0, 0, 0, 0, 0});
	SkillTable.insert(SkillTable.end(), 3 * sizeof(double), 0); // Scaling.
	std::vector<uint8> Icon;
	AcCoreTest::AppendWords(Icon, {IconId, 0, 2, 2, 21, 16, Pixel, Pixel, Pixel, Pixel});
	std::vector<uint8> Properties;
	AcCoreTest::AppendWords(Properties, {0x39000001, 0, 0, 0}); // The UI library's (empty) master property table.
	if (!TestTrue(TEXT("write the session's portal and language DATs"),
		AcCoreTest::WriteMovementDat(*(Root / TEXT("client_portal.dat")),
			{{AcCore::CharacterSkillTableDatId, SkillTable}, {IconId, Icon}, {0x39000001, Properties}}) &&
		AcCoreTest::WriteMovementDat(*(Root / TEXT("client_local_English.dat")), {})))
	{
		return false;
	}

	const AcOriginalView::FDatSource Session = AcOriginalView::FDatSource::Select(true, &Root, FString());
	const UTexture2D* Drawn = AcUiClassicArt::FindSkillIcon(ServerSkill, Session, nullptr);
	if (TestNotNull(TEXT("a skill only the session's table has draws the session's icon"), Drawn))
	{
		TestEqual(TEXT("at that icon's size"), Drawn->GetSizeX(), 2);
	}
	TestNull(TEXT("a skill neither table has stays blank"), AcUiClassicArt::FindSkillIcon(ServerSkill + 1, Session, nullptr));
	TestNull(TEXT("a retail session reads no server table"),
		AcUiClassicArt::FindSkillIcon(ServerSkill, AcOriginalView::FDatSource{Root, false}, nullptr));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

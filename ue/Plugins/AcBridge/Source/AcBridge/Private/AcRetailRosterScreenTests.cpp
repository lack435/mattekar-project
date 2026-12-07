#include "AcRetailRosterScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcOriginalViewRetailArt.h"
#include "AcRetailWindowSurface.h"
#include "AcUiModelTestAccess.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailRosterHostTest,
	"Mattekar.UI.PreWorld.RetailRosterActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailRosterHostTest::RunTest(const FString&)
{
	if (&IAcOriginalViewUiAppearance::GetRetail().Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the hosted roster is unavailable"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcRetailRosterScreen* Screen = CreateWidget<UAcRetailRosterScreen>(Viewport.World,
		UAcRetailRosterScreen::StaticClass());
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	FAcPreWorldIdentityValue First;
	First.Gid = 0x50000001u;
	First.DisplayName = TEXT("First Character");
	First.bEnterEligible = true;
	First.bDeleteEligible = true;
	FAcPreWorldIdentityValue Second = First;
	Second.Gid = 0x50000002u;
	Second.DisplayName = TEXT("Second Character");
	Second.RosterOrder = 1;
	FAcUiModelTestAccess::SetPreWorldRoster(*Domain->GetModel(), AC_PREWORLD_MODE_CHARACTER_LIST,
		static_cast<uint32>(First.Gid), 3u, {First, Second});
	TArray<uint32> Submitted;
	FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [&Submitted](uint32 Operation)
	{
		Submitted.Add(Operation);
		return true;
	});
	if (!TestTrue(TEXT("The roster builds from the installed layout"), Screen && Screen->Prepare(*Domain, TEXT("World"))))
	{
		return false;
	}
	const FAcRetailWindow& Window = static_cast<const FAcRetailWindow&>(*Screen->RosterWindow);
	const auto Pixel = [&Window](int32 X, int32 Y)
	{
		const AcCore::FUiCanvas& Canvas = Window.GetCanvas();
		const size_t Index = static_cast<size_t>(Y) * Canvas.Width + X;
		return Index < Canvas.Pixels.size() ? Canvas.Pixels[Index] : 0u;
	};
	Screen->RosterWindow->GetBrush();
	// These background locations 32 pixels apart differ in stock's JPEG and match in the missing-image tile.
	TestNotEqual(TEXT("The roster paints its background instead of the fallback tile"), Pixel(650, 288), Pixel(682, 288));
	const uint32 FirstBefore = Pixel(170, 224);
	const uint32 SecondBefore = Pixel(170, 240);
	TestTrue(TEXT("The first selected row draws gold"), FColor(FirstBefore).R > FColor(FirstBefore).B);
	uint32 ListId = 0;
	int32 Row = INDEX_NONE;
	if (!TestTrue(TEXT("The second character is a live hit target"),
		Screen->RosterWindow->FindItemSlotAt(FIntPoint(60, 232), ListId, Row)))
	{
		return false;
	}
	Screen->RosterSurface->OnSlotPressed(ListId, Row);
	TestEqual(TEXT("The row press requests selection once"), Submitted, TArray<uint32>{AC_PREWORLD_OPERATION_SELECT});
	TestEqual(TEXT("The row press selects the character at that position"),
		Domain->GetPresentedSelectedGid(), static_cast<uint32>(Second.Gid));
	FAcUiModelTestAccess::AnswerPreWorldOperation(*Domain);
	FAcUiModelTestAccess::SetPreWorldRoster(*Domain->GetModel(), AC_PREWORLD_MODE_CHARACTER_LIST,
		static_cast<uint32>(Second.Gid), 3u, {First, Second});
	Screen->PresentRoster();
	Screen->RosterWindow->GetBrush();
	TestNotEqual(TEXT("The first row loses its selection art"), Pixel(170, 224), FirstBefore);
	TestNotEqual(TEXT("The second row gains selection art"), Pixel(170, 240), SecondBefore);
	const FColor SecondAfter(Pixel(170, 240));
	TestTrue(TEXT("The second selected row draws gold"), SecondAfter.R > SecondAfter.B);
	Submitted.Reset();

	const FIntPoint DeleteButtonPixel(120, 570);
	Screen->RosterWindow->MovePointer(DeleteButtonPixel);
	Screen->RosterWindow->PressPointer(1.0);
	const uint32 DeleteClick = Screen->RosterWindow->ReleasePointer();
	if (!TestEqual(TEXT("The enabled Delete button takes the click"), DeleteClick, 0x1000039Fu))
	{
		return false;
	}
	Screen->RosterSurface->OnButtonClicked(DeleteClick);
	if (!TestNotNull(TEXT("Delete opens the retail confirmation"), Screen->DialogSurface.Get()))
	{
		return false;
	}
	Screen->AnswerDialog(0x2Eu);
	TestTrue(TEXT("Done without the stock token submits nothing"), Submitted.IsEmpty());
	for (TCHAR Character : FString(TEXT("DELETE")))
	{
		Screen->DialogSurface->OnEditCharacter(Character);
	}
	Screen->AnswerDialog(0x2Eu);
	TestEqual(TEXT("The confirmation submits a single deletion"), Submitted, TArray<uint32>{AC_PREWORLD_OPERATION_DELETE});
	return true;
}

#endif

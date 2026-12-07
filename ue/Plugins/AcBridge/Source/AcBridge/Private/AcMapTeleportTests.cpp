#include "MattekarMapSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapCoordinates.h"
#include "AcUiModelTestAccess.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// Dev helper (#4917): Ctrl+click on the Map asks to teleport there only when the character may (an admin), once, as the
// server's own @tele with the spot's coordinates.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapTeleportTest,
	"Mattekar.UI.Map.CtrlClickTeleport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapTeleportTest::RunTest(const FString&)
{
	const FString ScratchDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MapTeleportTests"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
	};
	UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(GameInstance);
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, ScratchDir);
	FVector2D Holtburg;
	TestTrue(TEXT("Holtburg is on the map"), AcMapCoordinates::ToNormalized(33.6, 42.1, Holtburg));

	TestFalse(TEXT("a character that is no admin is not teleported"), Map->RequestTeleport(Holtburg));
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	TestFalse(TEXT("so nothing is asked"), Map->ConsumeTeleportRequest(EastWest, NorthSouth));

	Map->SetTeleportAllowed(true);
	TestTrue(TEXT("an admin is"), Map->RequestTeleport(Holtburg));
	TestTrue(TEXT("the teleport is asked once"), Map->ConsumeTeleportRequest(EastWest, NorthSouth));
	TestTrue(TEXT("to the spot clicked"), FMath::IsNearlyEqual(EastWest, 33.6, 1e-6) && FMath::IsNearlyEqual(NorthSouth, 42.1, 1e-6));
	TestFalse(TEXT("and only once"), Map->ConsumeTeleportRequest(EastWest, NorthSouth));
	TestTrue(TEXT("the Map says so"), Map->GetMarkerPlayerMessage().Contains(TEXT("42.1N, 33.6E")));

	Map->ReportTeleportNotSent();
	TestTrue(TEXT("a teleport the client could not take is reported as a failure"), Map->IsMarkerPlayerMessageWarning());

	TestTrue(TEXT("asked again"), Map->RequestTeleport(Holtburg));
	Map->SetTeleportAllowed(false);
	TestFalse(TEXT("a teleport not yet sent is dropped when the character may no longer"),
		Map->ConsumeTeleportRequest(EastWest, NorthSouth));

	TestEqual(TEXT("the server's command, latitude first"), UMattekarMapSubsystem::MakeTeleportCommand(33.6, 42.1),
		FString(TEXT("@tele 42.10N 33.60E")));
	TestEqual(TEXT("south and west"), UMattekarMapSubsystem::MakeTeleportCommand(-5.25, -71.333),
		FString(TEXT("@tele 71.33S 5.25W")));
	return true;
}

#endif

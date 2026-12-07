#if WITH_DEV_AUTOMATION_TESTS
#include "AcArchitectureLightingLibrary.h"

#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Misc/Guid.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcArchitectureLightingSaveTest,
	"Mattekar.Rendering.Presentation.DungeonWindingValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcArchitectureLightingSaveTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("reference mesh"), Cube)) { return false; }
	const FString Path = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/LightingGuardProbe_") +
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*Path);
	ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };
	UStaticMesh* Probe = DuplicateObject<UStaticMesh>(Cube, Package);
	TestTrue(TEXT("a new dungeon kit passes the shared save check"),
		UAcArchitectureLightingLibrary::CheckDungeonMeshWinding(Probe).IsEmpty());
	Probe->GetMeshDescription(0)->ReverseAllPolygonFacing();
	TestFalse(TEXT("the same future kit is refused when mirrored, without an earth-kit registration"),
		UAcArchitectureLightingLibrary::CheckDungeonMeshWinding(Probe).IsEmpty());
	UMaterial* Foliage = NewObject<UMaterial>();
	Foliage->TwoSided = true;
	Probe->SetMaterial(0, Foliage);
	TestTrue(TEXT("two-sided foliage is outside the one-sided architecture winding rule"),
		UAcArchitectureLightingLibrary::CheckDungeonMeshWinding(Probe).IsEmpty());
	TestTrue(TEXT("engine assets are outside dungeon save validation"),
		UAcArchitectureLightingLibrary::CheckDungeonMeshWinding(Cube).IsEmpty());
	return true;
}
#endif

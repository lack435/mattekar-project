#include "AcPortalAssetResolver.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

// #7157: Original View's entry selects the Classic portal row and its exit selects the Remastered row again. Once a
// row has been loaded, switching to it must not load anything: a synchronous load there stalls the entry's frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalRenditionResidentTest, "Mattekar.Streaming.Portal.RenditionResident",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalRenditionResidentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcPortalAssetResolver* Resolver = NewObject<UAcPortalAssetResolver>();
	// No asynchronous request: this test is about what a switch loads on the game thread.
	Resolver->bCompanionsRequested = true;
	const FString ClassicMaster = TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial");
	const FString RemasteredMaster = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
	Resolver->Definitions[0] = {0x02000001u, FString(), ClassicMaster, ClassicMaster, ClassicMaster, ClassicMaster};
	Resolver->Definitions[2] = {0u, TEXT("/Engine/BasicShapes/Cube.Cube"), RemasteredMaster, RemasteredMaster,
		RemasteredMaster, RemasteredMaster};

	Resolver->Prepare(2);
	const UMaterialInterface* Remastered = Resolver->PortalBackdropMaster;
	const UStaticMesh* RemasteredTunnel = Resolver->PortalTunnelMesh;
	Resolver->Prepare(0);
	const UMaterialInterface* Classic = Resolver->PortalBackdropMaster;
	if (!TestNotNull(TEXT("the Remastered row loads"), Remastered) || !TestNotNull(TEXT("with its tunnel"), RemasteredTunnel) ||
		!TestNotNull(TEXT("the Classic row loads"), Classic) || !TestTrue(TEXT("a different master"), Classic != Remastered))
	{
		return false;
	}

	// Paths that cannot load: a switch that went back to disk would fail and fall to a lower row.
	const FString Missing = TEXT("/Game/Mattekar/Missing/M_Missing.M_Missing");
	for (FAcPortalEffectsAssetDefinition& Definition : Resolver->Definitions)
	{
		if (Definition.IsComplete())
		{
			Definition.TunnelMeshPath = Definition.TunnelMeshPath.IsEmpty() ? FString() : Missing;
			Definition.BackdropMasterPath = Definition.CompositeMasterPath = Missing;
			Definition.WarpMasterPath = Definition.DissolveMasterPath = Missing;
		}
	}
	Resolver->Prepare(2);
	TestEqual(TEXT("switching back to Remastered selects it"), Resolver->ActiveRenditionIndex, 2);
	TestTrue(TEXT("from the objects it already holds"), Resolver->PortalBackdropMaster == Remastered &&
		Resolver->PortalTunnelMesh == RemasteredTunnel);
	Resolver->Prepare(0);
	TestEqual(TEXT("and Original View's Classic row again"), Resolver->ActiveRenditionIndex, 0);
	TestTrue(TEXT("without loading it"), Resolver->PortalBackdropMaster == Classic);

	Resolver->Reset();
	TestNull(TEXT("a reset lets the rows go"), Resolver->Resident[2].BackdropMaster.Get());
	return true;
}

#endif

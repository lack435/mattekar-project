#if WITH_DEV_AUTOMATION_TESTS
#include "AcInstancedLod.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInstancedLodMatchTest, "Mattekar.WorldArt.InstancedLodMatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInstancedLodMatchTest::RunTest(const FString&)
{
	// The tall fern's import pads its bounds 140 cm for wind; the engine cube has no padding.
	UStaticMesh* Fern = LoadObject<UStaticMesh>(nullptr, TEXT(
		"/Game/Mattekar/Rendition/WorldArt/ForestTallFern/forest-tall-fern-v3/StaticMeshes/forest-tall-fern-v3.forest-tall-fern-v3"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	IConsoleVariable* Match = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Foliage.MatchInstancedLods"));
	if (!TestNotNull(TEXT("fern"), Fern) || !TestNotNull(TEXT("cube"), Cube) || !TestNotNull(TEXT("console variable"), Match))
	{
		return false;
	}
	Fern->WaitForPendingInitOrStreaming();
	Cube->WaitForPendingInitOrStreaming();

	UHierarchicalInstancedStaticMeshComponent* Padded = NewObject<UHierarchicalInstancedStaticMeshComponent>(GetTransientPackage());
	Padded->SetStaticMesh(Fern);
	UHierarchicalInstancedStaticMeshComponent* Plain = NewObject<UHierarchicalInstancedStaticMeshComponent>(GetTransientPackage());
	Plain->SetStaticMesh(Cube);

	const int32 Original = Match->GetInt();
	Match->Set(1, ECVF_SetByCode);
	AcInstancedLod::MatchComponentSwaps(*Padded);
	AcInstancedLod::MatchComponentSwaps(*Plain);
	// A matched copy swaps where a plain component does: its LOD sphere times the scale is the
	// asset's padded sphere.
	const float Geometry = Fern->GetRenderData()->Bounds.SphereRadius;
	TestEqual(TEXT("the padded copy swaps at the asset bounds' distance"),
		Geometry * Padded->GetLODDistanceScale(), static_cast<float>(Fern->GetBounds().SphereRadius), 1.0f);
	TestTrue(TEXT("the fern's padding moves its swaps out"), Padded->GetLODDistanceScale() > 2.0f);
	TestEqual(TEXT("an unpadded copy keeps the engine's distances"), Plain->GetLODDistanceScale(), 1.0f, 1.0e-3f);

	// The GPU scene sizes a plain instanced copy by its asset box diagonal, so the match brings that
	// down to the asset sphere a plain component uses.
	UInstancedStaticMeshComponent* Gpu = NewObject<UInstancedStaticMeshComponent>(GetTransientPackage());
	Gpu->SetStaticMesh(Fern);
	AcInstancedLod::MatchComponentSwaps(*Gpu);
	TestEqual(TEXT("a GPU-scene copy swaps at the asset sphere's distance"),
		static_cast<float>(Fern->GetBounds().BoxExtent.Length()) * Gpu->GetLODDistanceScale(),
		static_cast<float>(Fern->GetBounds().SphereRadius), 1.0f);

	// Low and Medium quality pull foliage LODs in with foliage.LODDistanceScale, which the engine
	// applies to hierarchical components only: the GPU-scene copy takes it, the hierarchical one not.
	{
		const float GpuAtFull = Gpu->GetLODDistanceScale();
		const float PaddedAtFull = Padded->GetLODDistanceScale();
		// Restores the quality tier's value at its own priority, so later tiers still move it.
		FAcConsoleVariableOverride Foliage;
		Foliage.Apply(TEXT("foliage.LODDistanceScale"), FString::SanitizeFloat(.5f * IConsoleManager::Get()
			.FindConsoleVariable(TEXT("foliage.LODDistanceScale"))->GetFloat()));
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		TestEqual(TEXT("a lower foliage scale pulls the GPU-scene copy's swaps in"), Gpu->GetLODDistanceScale(), GpuAtFull * .5f, 1.0e-4f);
		TestEqual(TEXT("the hierarchical copy leaves it to the engine"), Padded->GetLODDistanceScale(), PaddedAtFull, 1.0e-4f);
		Foliage.Restore();
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		TestEqual(TEXT("restoring the scale restores the distances"), Gpu->GetLODDistanceScale(), GpuAtFull, 1.0e-4f);
	}
	Gpu->MarkAsGarbage();

	// The proxy scales its sphere by the instances' average scale (the middle of the per-axis
	// range) before adding the material's WPO allowance; a plain component scales the asset
	// bounds alone. Banner cloth carries a 40 cm allowance.
	if (UMaterialInterface* Banner = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/SharedFortifications/M_banner_cloth.M_banner_cloth")))
	{
		UHierarchicalInstancedStaticMeshComponent* Swaying =
			NewObject<UHierarchicalInstancedStaticMeshComponent>(GetTransientPackage());
		Swaying->SetStaticMesh(Cube);
		Swaying->SetMaterial(0, Banner);
		Swaying->AddInstance(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1.0)), false);
		Swaying->AddInstance(FTransform(FQuat::Identity, FVector(500.0, 0.0, 0.0), FVector(3.0)), false);
		AcInstancedLod::MatchComponentSwaps(*Swaying);
		const float Wpo = Banner->GetMaxWorldPositionOffsetDisplacement();
		const float Radius = Cube->GetRenderData()->Bounds.SphereRadius;
		TestTrue(TEXT("the banner allowance is set"), Wpo > 0.0f);
		TestEqual(TEXT("the swaying copy swaps at the plain distance at the average scale"),
			(Radius * 2.0f + Wpo) * Swaying->GetLODDistanceScale(),
			static_cast<float>(Cube->GetBounds().SphereRadius) * 2.0f, 1.0f);

		Swaying->MarkAsGarbage();
	}
	else
	{
		AddError(TEXT("banner cloth material missing"));
	}

	// Switching the match off re-applies to resident copies, and back on restores the match.
	Match->Set(0, ECVF_SetByCode);
	TestEqual(TEXT("off: the engine's instanced distances"), Padded->GetLODDistanceScale(), 1.0f);
	Match->Set(1, ECVF_SetByCode);
	TestTrue(TEXT("on again: matched"), Padded->GetLODDistanceScale() > 2.0f);

	Match->Set(Original, ECVF_SetByCode);
	Padded->MarkAsGarbage();
	Plain->MarkAsGarbage();
	return true;
}
#endif

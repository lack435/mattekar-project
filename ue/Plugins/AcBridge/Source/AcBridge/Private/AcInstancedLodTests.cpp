#if WITH_DEV_AUTOMATION_TESTS
#include "AcInstancedLod.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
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
	// High's foliage scale, whatever tier the editor runs at (#8798: PIE adopts the developer's saved tier).
	FAcConsoleVariableOverride FullFoliage;
	FullFoliage.Apply(TEXT("foliage.LODDistanceScale"), TEXT("1.0"));
	FAcConsoleVariableOverride MeshScale;
	MeshScale.Apply(TEXT("r.StaticMeshLODDistanceScale"), TEXT("1.0"));
	IConsoleManager::Get().CallAllConsoleVariableSinks();
	ON_SCOPE_EXIT
	{
		FullFoliage.Restore();
		MeshScale.Restore();
		IConsoleManager::Get().CallAllConsoleVariableSinks();
	};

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

	// The engine divides a GPU-scene copy's screen size by r.StaticMeshLODDistanceScale and multiplies it
	// back by the copy's own scale, so carrying it keeps the swap in place; a hierarchical copy never sees it.
	{
		const float GpuAtOne = Gpu->GetLODDistanceScale();
		const float PaddedAtOne = Padded->GetLODDistanceScale();
		FAcConsoleVariableOverride Nearer;
		Nearer.Apply(TEXT("r.StaticMeshLODDistanceScale"), TEXT("0.5"));
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		TestEqual(TEXT("the mesh scale leaves the GPU-scene copy's swaps in place"), Gpu->GetLODDistanceScale(), GpuAtOne * .5f, 1.0e-4f);
		TestEqual(TEXT("the hierarchical copy ignores the mesh scale"), Padded->GetLODDistanceScale(), PaddedAtOne, 1.0e-4f);
		Nearer.Restore();
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		TestEqual(TEXT("restoring the mesh scale restores the copy's"), Gpu->GetLODDistanceScale(), GpuAtOne, 1.0e-4f);
	}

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

	// Bare Winter trees keep wider swap spacing at Low (0.25 -> 0.82) and Medium (0.50 -> 0.88)
	// across both GPU-scene and hierarchical copies so open sightlines do not cluster swaps (#8512).
	if (UStaticMesh* BareTree = LoadObject<UStaticMesh>(nullptr, TEXT(
		"/Game/Mattekar/Rendition/WorldArt/WinterTrees/SM_Bare_temperate-wind-broadleaf.SM_Bare_temperate-wind-broadleaf")))
	{
		BareTree->WaitForPendingInitOrStreaming();
		UInstancedStaticMeshComponent* BareGpu = NewObject<UInstancedStaticMeshComponent>(GetTransientPackage());
		BareGpu->SetStaticMesh(BareTree);
		AcInstancedLod::MatchComponentSwaps(*BareGpu);
		UHierarchicalInstancedStaticMeshComponent* BareHism =
			NewObject<UHierarchicalInstancedStaticMeshComponent>(GetTransientPackage());
		BareHism->SetStaticMesh(BareTree);
		AcInstancedLod::MatchComponentSwaps(*BareHism);

		const float GpuBase = AcInstancedLod::MatchScale(*BareGpu);
		const float HismBase = AcInstancedLod::MatchScale(*BareHism);
		{
			FAcConsoleVariableOverride Foliage;
			Foliage.Apply(TEXT("foliage.LODDistanceScale"), TEXT("0.25"));
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			TestEqual(TEXT("bare tree GPU-scene copy floors Low scale to 0.82"),
				BareGpu->GetLODDistanceScale(), GpuBase * 0.82f, 1.0e-4f);
			TestEqual(TEXT("bare tree HISM counter-scales Low to effective 0.82"),
				BareHism->GetLODDistanceScale() * 0.25f, HismBase * 0.82f, 1.0e-4f);

			Foliage.Apply(TEXT("foliage.LODDistanceScale"), TEXT("0.5"));
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			TestEqual(TEXT("bare tree GPU-scene copy remaps Medium scale to 0.88"),
				BareGpu->GetLODDistanceScale(), GpuBase * 0.88f, 1.0e-4f);
			TestEqual(TEXT("bare tree HISM counter-scales Medium to effective 0.88"),
				BareHism->GetLODDistanceScale() * 0.50f, HismBase * 0.88f, 1.0e-4f);

			Foliage.Apply(TEXT("foliage.LODDistanceScale"), TEXT("1.0"));
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			TestEqual(TEXT("bare tree GPU-scene copy keeps 1.0 at High"),
				BareGpu->GetLODDistanceScale(), GpuBase, 1.0e-4f);
			TestEqual(TEXT("bare tree HISM keeps 1.0 at High"),
				BareHism->GetLODDistanceScale(), HismBase, 1.0e-4f);

			Foliage.Apply(TEXT("foliage.LODDistanceScale"), TEXT("0"));
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			TestEqual(TEXT("bare tree GPU-scene copy skips remap at zero foliage scale"),
				BareGpu->GetLODDistanceScale(), 0.0f, 1.0e-4f);
			TestEqual(TEXT("bare tree HISM skips counter-scale at zero foliage scale"),
				BareHism->GetLODDistanceScale(), HismBase, 1.0e-4f);

			Foliage.Restore();
			IConsoleManager::Get().CallAllConsoleVariableSinks();
		}
		BareGpu->MarkAsGarbage();
		BareHism->MarkAsGarbage();
	}
	else
	{
		AddError(TEXT("bare winter tree mesh missing"));
	}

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInstancedLodFadeSwitchTest,
	"Mattekar.WorldArt.InstancedLodFade.SwitchDrivesEngine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInstancedLodFadeSwitchTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	// Toggling ac.Foliage.LodFade drives the three engine fade cvars and cleanly restores them on off.
	IConsoleVariable* const LodFade = Console.FindConsoleVariable(TEXT("ac.Foliage.LodFade"));
	IConsoleVariable* const Range = Console.FindConsoleVariable(TEXT("r.InstanceCulling.LODFadeRange"));
	IConsoleVariable* const MaxWidth = Console.FindConsoleVariable(TEXT("r.InstanceCulling.LODFadeMaxWorldWidth"));
	IConsoleVariable* const LargeScreen = Console.FindConsoleVariable(TEXT("r.InstanceCulling.LODFadeLargeScreenSize"));
	if (!TestNotNull(TEXT("ac.Foliage.LodFade"), LodFade)
		|| !TestNotNull(TEXT("r.InstanceCulling.LODFadeRange"), Range)
		|| !TestNotNull(TEXT("r.InstanceCulling.LODFadeMaxWorldWidth"), MaxWidth)
		|| !TestNotNull(TEXT("r.InstanceCulling.LODFadeLargeScreenSize"), LargeScreen))
	{
		return false;
	}
	FAcConsoleVariableOverride SavedFade;
	SavedFade.Apply(TEXT("ac.Foliage.LodFade"), TEXT("0"));
	ON_SCOPE_EXIT
	{
		SavedFade.Restore();
	};
	// The fade is on by default, so the engine's own values show only while it is off.
	const float OriginalRange = Range->GetFloat();
	const float OriginalMaxWidth = MaxWidth->GetFloat();
	const float OriginalLargeScreen = LargeScreen->GetFloat();
	TestEqual(TEXT("off: the engine does not fade"), OriginalRange, 0.0f, 1.0e-5f);
	AcInstancedLod::ApplyLodFadeStartupDefault();
	TestEqual(TEXT("startup leaves a fade that was turned off alone"), Range->GetFloat(), 0.0f, 1.0e-5f);

	SavedFade.Set(TEXT("1"));
	TestTrue(TEXT("enabled state reflects switch"), AcInstancedLod::IsLodFadeEnabled());
	TestEqual(TEXT("range set when on"), Range->GetFloat(), 0.08f, 1.0e-5f);
	TestEqual(TEXT("max world width set when on"), MaxWidth->GetFloat(), 400.0f, 1.0e-3f);
	TestEqual(TEXT("large screen taper set when on"), LargeScreen->GetFloat(), 0.40f, 1.0e-5f);

	// A start has the switch on by its default, which runs no callback: startup itself sets the engine's values.
	for (IConsoleVariable* const Variable : {Range, MaxWidth, LargeScreen})
	{
		Variable->Unset(ECVF_SetByGameOverride);
	}
	TestEqual(TEXT("range before startup"), Range->GetFloat(), OriginalRange, 1.0e-5f);
	AcInstancedLod::ApplyLodFadeStartupDefault();
	TestEqual(TEXT("range set by startup"), Range->GetFloat(), 0.08f, 1.0e-5f);
	TestEqual(TEXT("max world width set by startup"), MaxWidth->GetFloat(), 400.0f, 1.0e-3f);
	TestEqual(TEXT("large screen taper set by startup"), LargeScreen->GetFloat(), 0.40f, 1.0e-5f);

	SavedFade.Set(TEXT("0"));
	TestFalse(TEXT("disabled state reflects switch"), AcInstancedLod::IsLodFadeEnabled());
	TestEqual(TEXT("range restored when off"), Range->GetFloat(), OriginalRange, 1.0e-5f);
	TestEqual(TEXT("max world width restored when off"), MaxWidth->GetFloat(), OriginalMaxWidth, 1.0e-3f);
	TestEqual(TEXT("large screen taper restored when off"), LargeScreen->GetFloat(), OriginalLargeScreen, 1.0e-5f);
	return true;
}
#endif

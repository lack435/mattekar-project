// Issue #4995: an authored mesh saves with standard tangents unless it says why it needs high-precision ones. The rule
// runs here on a probe mesh; the Rendition mesh save guard (AcReducedLodSectionsSaveGuard) refuses a save it rejects.

#include "AcAuthoredMeshTangents.h"
#include "AcHoltburgPreviewLibrary.h"

#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredMeshTangentsRuleTest,
	"Mattekar.Rendering.Presentation.AuthoredMeshTangents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredMeshTangentsRuleTest::RunTest(const FString&)
{
	const FLinearColor White = FLinearColor::White;
	UStaticMesh* Probe = UAcHoltburgPreviewLibrary::CreateGrassMesh(
		{FVector(0, 0, 0), FVector(100, 0, 0), FVector(0, 100, 0)}, {0, 1, 2}, {White, White, White},
		{FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1)}, UMaterial::GetDefaultMaterial(MD_Surface), FString());
	if (!TestNotNull(TEXT("probe mesh builds"), Probe) || !TestTrue(TEXT("probe has a LOD"), Probe->GetNumSourceModels() > 0))
	{
		return false;
	}
	FMetaData& MetaData = Probe->GetPackage()->GetMetaData();
	MetaData.RemoveValue(Probe, AcAuthoredMeshTangents::MetadataTag);
	Probe->GetSourceModel(0).BuildSettings.bUseHighPrecisionTangentBasis = false;
	TestTrue(TEXT("standard tangents pass"), AcAuthoredMeshTangents::Check(*Probe).IsEmpty());

	Probe->GetSourceModel(0).BuildSettings.bUseHighPrecisionTangentBasis = true;
	TestTrue(TEXT("high-precision tangents without a reason are refused"),
		AcAuthoredMeshTangents::Check(*Probe).Contains(TEXT("high-precision tangents")));
	MetaData.SetValue(Probe, AcAuthoredMeshTangents::MetadataTag, TEXT(""));
	TestFalse(TEXT("an empty reason does not count"), AcAuthoredMeshTangents::Check(*Probe).IsEmpty());
	MetaData.SetValue(Probe, AcAuthoredMeshTangents::MetadataTag, TEXT("glossy enamel bands at 8 bits"));
	TestTrue(TEXT("a stated reason passes"), AcAuthoredMeshTangents::Check(*Probe).IsEmpty());
	MetaData.RemoveValue(Probe, AcAuthoredMeshTangents::MetadataTag);
	Probe->GetSourceModel(0).BuildSettings.bUseHighPrecisionTangentBasis = false;
	return true;
}

#endif

// Issue #3634: an in-place material rebuild starts from an empty graph. The engine's
// DeleteAllMaterialExpressions skips about every other node, so the generators clear through
// UAcSurfaceMaterialGeneratorLibrary::ClearExpressions instead.

#include "AcSurfaceMaterialGeneratorLibrary.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMaterialClearTest, "Mattekar.Materials.ClearExpressions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMaterialClearTest::RunTest(const FString&)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	for (int32 Index = 0; Index < 7; ++Index)
	{
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConstant::StaticClass());
	}
	Material->GetEditorOnlyData()->Roughness.Connect(0, Material->GetExpressions()[0]);
	UAcSurfaceMaterialGeneratorLibrary::ClearExpressions(*Material);
	TestEqual(TEXT("every expression is deleted"), Material->GetExpressions().Num(), 0);
	TestTrue(TEXT("no output still points at a deleted expression"),
		!Material->GetEditorOnlyData()->Roughness.Expression);
	UAcSurfaceMaterialGeneratorLibrary::ClearExpressions(*Material);
	TestEqual(TEXT("an empty graph stays empty"), Material->GetExpressions().Num(), 0);
	return true;
}

#endif

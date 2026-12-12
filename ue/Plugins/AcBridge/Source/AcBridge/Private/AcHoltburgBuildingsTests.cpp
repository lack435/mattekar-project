#include "AcHoltburgBuildings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcChimneyFlues.h"
#include "AcTownDecorationAssets.h"
#include "AcCottageInterior.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgBuildingDetailTest,
    "Mattekar.Rendering.HoltburgBuildingDetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One unshared wall quad (two triangles, UVs spanning 0..1) as its own shell section.
static void AddWall(AcHoltburgBuildings::FShell& Shell, uint32 Surface, FVector3f Origin, FVector3f Right, FVector3f Up)
{
    const FVector3f Normal = FVector3f::CrossProduct(Right, Up).GetSafeNormal();
    const FVector3f Corners[4] = {Origin, Origin + Right, Origin + Right + Up, Origin + Up};
    const FVector2f Uvs[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    const uint32 Base = static_cast<uint32>(Shell.Positions.Num());
    for (int32 Corner = 0; Corner < 4; ++Corner)
    {
        Shell.Positions.Add(Corners[Corner]);
        Shell.Normals.Add(Normal);
        Shell.Tangents.Add(Right.GetSafeNormal());
        Shell.Uvs.Add(Uvs[Corner]);
    }
    AcHoltburgBuildings::FShellSection Section;
    Section.Surface = Surface;
    Section.Slot = Shell.Sections.Num();
    Section.FirstIndex = static_cast<uint32>(Shell.Indices.Num());
    Section.NumTriangles = 2;
    Section.bHasMaterial = true;
    Shell.Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
    Shell.Sections.Add(Section);
    FBox Box(ForceInit);
    for (const FVector3f& Position : Shell.Positions) { Box += FVector(Position); }
    Shell.Bounds = FBoxSphereBounds(Box);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOpenChimneyTest, "Mattekar.Rendering.OpenChimney",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOpenChimneyTest::RunTest(const FString&)
{
	using namespace AcHoltburgBuildings;
	FShell Shell;
	constexpr uint32 Smith = 0x01000C1E;
	// Sloped lid and its adjoining wall share slot zero. A parallel face in
	// another part of the same building must survive the cut.
	AddWall(Shell, 0x08000370, {-100, -1050, 1000}, {200, 0, -25}, {0, 150, 0});
	AddWall(Shell, 0x08000370, {-100, -1050, 1000}, {200, 0, -25}, {0, 0, -200});
	AddWall(Shell, 0x08000370, {300, -1050, 1000}, {200, 0, -25}, {0, 150, 0});
	Shell.Sections[0].NumTriangles = 6;
	Shell.Sections.SetNum(1);
	AddWall(Shell, 0x080001A5, {0, 0, 0}, {100, 0, 0}, {0, 0, 80});
	AddWall(Shell, 0x0800074E, {0, 0, 80}, {100, 0, 0}, {0, 0, 120});
	const TSharedPtr<FDetail> Closed = Generate(Shell);
	Shell.Chimney = AcChimneyFlues::Find(Smith);
	const TSharedPtr<FDetail> Open = Generate(Shell);
	TestTrue(TEXT("Only the two sloped cap triangles are removed"),
		Open->SkipReason.IsEmpty() && Open->OpenChimney && Open->Triangles + 2 == Closed->Triangles);
	TestTrue(TEXT("Same smith preloads the crown outside Holtburg"),
		AcTownDecorationAssets::RequiredSets(0x1234, Smith).Contains(AcTownDecorationAssets::ESet::ChimneyFlues));
	TestFalse(TEXT("Unrelated building does not request chimney art"),
		AcTownDecorationAssets::RequiredSets(0x1234, 0).Contains(AcTownDecorationAssets::ESet::ChimneyFlues));
	return true;
}

bool FAcHoltburgBuildingDetailTest::RunTest(const FString& Parameters)
{
    using namespace AcHoltburgBuildings;
    FShell Shell;
    AddWall(Shell, 0x080001A5, FVector3f(0, 0, 0), FVector3f(1000, 0, 0), FVector3f(0, 0, 120));   // foundation
    AddWall(Shell, 0x0800074E, FVector3f(0, 0, 120), FVector3f(1000, 0, 0), FVector3f(0, 0, 300)); // timber and plaster
    const TSharedPtr<FDetail> Detail = Generate(Shell);
    if (!TestTrue(TEXT("two detailed sections generate"), Detail.IsValid() && Detail->SkipReason.IsEmpty())) { return false; }
    TestTrue(TEXT("every source section keeps a recipe"), Detail->Recipes.Num() >= 2);
    TestEqual(TEXT("foundation role"), Detail->Recipes[0].Role, 2);
    TestTrue(TEXT("foundation gets the detail material with its UV repeat"),
        Detail->Recipes[0].bDetailMaterial && Detail->Recipes[0].bHasSurfaceRepeat);
    TestEqual(TEXT("timber role"), Detail->Recipes[1].Role, 1);
    TestTrue(TEXT("foundation faces are subdivided"), Detail->Triangles > 4);
    TestEqual(TEXT("description holds every triangle"), Detail->Description.Triangles().Num(), Detail->Triangles);
    TestEqual(TEXT("one polygon group per recipe"), Detail->Description.PolygonGroups().Num(), Detail->Recipes.Num());

    // Runtime streaming prepares the master before generating or installing detail.
    // Keep this test independent of the store/deck tests and their asset residency.
    if (!TestNotNull(TEXT("Prepared building master"), LoadObject<UMaterialInterface>(nullptr,
        AcTownDecorationAssets::BuildingMasterPath))) { return false; }
    TestNull(TEXT("an unprepared detail builds no mesh"), BuildMesh(*GetTransientPackage(), *Detail));
    PrepareMesh(*Detail);
    TestTrue(TEXT("preparing leaves render data in place of the description"),
        Detail->RenderData.IsValid() && Detail->Description.Triangles().Num() == 0 && Detail->SkipReason.IsEmpty());
    UStaticMesh* Mesh = BuildMesh(*GetTransientPackage(), *Detail);
    if (TestNotNull(TEXT("static mesh built from the generated detail"), Mesh))
    {
        TestFalse(TEXT("the mesh consumed the prepared render data"), Detail->RenderData.IsValid());
        const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
        TestEqual(TEXT("one render section per recipe"), Lod.Sections.Num(), Detail->Recipes.Num());
        TestEqual(TEXT("every generated triangle renders"), Lod.IndexBuffer.GetNumIndices(), Detail->Triangles * 3);
        for (int32 Slot = 0; Slot < Lod.Sections.Num(); ++Slot)
        {
            TestEqual(TEXT("section draws its own recipe's slot"), Lod.Sections[Slot].MaterialIndex, Slot);
        }
        TestTrue(TEXT("render bounds span the generated wall"), Mesh->GetBounds().BoxExtent.X > 450.0);
        // A reusable cottage needs the fitted shell outside Holtburg too: its
        // saved five-slot surface bindings cannot target the four-slot raw shell.
        Mesh->bAllowCPUAccess = true;
        auto* Source = NewObject<UStaticMeshComponent>();
        Source->SetStaticMesh(Mesh);
        TestTrue(TEXT("Cottage shell enters detail generation outside Holtburg"),
            Capture(*Source, 2, AcCottageInterior::ExteriorId).IsValid());
        // Holtburg's plain cottage was framed only in Holtburg; its model is framed everywhere (#7845).
        TestTrue(TEXT("A shared building model enters detail generation wherever it stands"),
            Capture(*Source, 2, 0x01002232).IsValid());
        TestFalse(TEXT("Unrelated exterior stays outside the shared building route"),
            Capture(*Source, 2, AcCottageInterior::ExteriorId + 1).IsValid());
        TestFalse(TEXT("Classic does not generate the remastered cottage shell"),
            Capture(*Source, 0, AcCottageInterior::ExteriorId).IsValid());
    }

    FShell Single;
    AddWall(Single, 0x080001A5, FVector3f(0, 0, 0), FVector3f(600, 0, 0), FVector3f(0, 0, 120));
    const TSharedPtr<FDetail> Skipped = Generate(Single);
    TestTrue(TEXT("a shell with one detailed section is skipped quietly"),
        Skipped.IsValid() && !Skipped->SkipReason.IsEmpty() && !Skipped->bSkipIsWarning);
    PrepareMesh(*Skipped);
    TestFalse(TEXT("a skipped detail prepares no render data"), Skipped->RenderData.IsValid());
    TestNull(TEXT("a skipped detail builds no mesh"), BuildMesh(*GetTransientPackage(), *Skipped));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgTwoSidedRoofFramingTest,
	"Mattekar.Rendering.HoltburgTwoSidedRoofFraming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgTwoSidedRoofFramingTest::RunTest(const FString&)
{
	AcHoltburgBuildings::FShell Shell{};
	AddWall(Shell, 0x0800074E, FVector3f(0, 0, 120), FVector3f(1000, 0, 0), FVector3f(0, 0, 300));
	AddWall(Shell, 0x08000660, FVector3f(0, -20, 400), FVector3f(1000, 0, 0), FVector3f(0, 100, 80));
	const TSharedPtr<AcHoltburgBuildings::FDetail> UpperOnly = AcHoltburgBuildings::Generate(Shell);
	if (!TestTrue(TEXT("upper roof generates framing"), UpperOnly->SkipReason.IsEmpty())) { return false; }

	// Runtime meshes emit the reverse side of a two-sided retail roof explicitly.
	// Its downward normal must not turn the space below the roof into a cut volume.
	AcHoltburgBuildings::FShellSection& Roof = Shell.Sections.Last();
	const uint32 FirstReverseVertex = static_cast<uint32>(Shell.Positions.Num());
	for (uint32 Index = 4; Index < FirstReverseVertex; ++Index)
	{
		const FVector3f Position = Shell.Positions[Index];
		const FVector3f Tangent = Shell.Tangents[Index];
		const FVector2f Uv = Shell.Uvs[Index];
		Shell.Positions.Add(Position);
		Shell.Normals.Add(-Shell.Normals[Index]);
		Shell.Tangents.Add(Tangent);
		Shell.Uvs.Add(Uv);
	}
	Shell.Indices.Append({FirstReverseVertex, FirstReverseVertex + 2, FirstReverseVertex + 1,
		FirstReverseVertex, FirstReverseVertex + 3, FirstReverseVertex + 2});
	Roof.NumTriangles += 2;
	const TSharedPtr<AcHoltburgBuildings::FDetail> BothSides = AcHoltburgBuildings::Generate(Shell);
	if (!TestTrue(TEXT("two-sided roof generates framing"), BothSides->SkipReason.IsEmpty())) { return false; }

	const auto FrameVertices = [](const AcHoltburgBuildings::FDetail& Detail)
	{
		TArray<FVector3f> Result;
		const FStaticMeshConstAttributes Attributes(Detail.Description);
		const auto Positions = Attributes.GetVertexPositions();
		const FPolygonGroupID Group(Detail.Recipes.Num() - 1);
		for (const FTriangleID Triangle : Detail.Description.GetPolygonGroupTriangles(Group))
		{
			for (const FVertexInstanceID Corner : Detail.Description.GetTriangleVertexInstances(Triangle))
			{
				Result.Add(Positions[Detail.Description.GetVertexInstanceVertex(Corner)]);
			}
		}
		return Result;
	};
	const TArray<FVector3f> Expected = FrameVertices(*UpperOnly);
	const TArray<FVector3f> Actual = FrameVertices(*BothSides);
	TestFalse(TEXT("exposed framing remains below the roof"), Expected.IsEmpty());
	TestTrue(TEXT("rendering the roof underside leaves the framing geometry unchanged"), Actual == Expected);
	return true;
}
#endif

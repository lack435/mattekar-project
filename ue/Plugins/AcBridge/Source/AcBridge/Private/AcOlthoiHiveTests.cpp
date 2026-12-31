#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiHive.h"
#include "AcOlthoiHiveStyle.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"
#include "Algo/Reverse.h"
#include "Math/Box.h"
#include "UObject/Package.h"

static FAcEnvCellPatch HiveTestPatch(const TArray<FVector>& Points)
{
	FAcEnvCellPatch Patch;
	Patch.Normal=FVector::CrossProduct(Points[1]-Points[0],Points[2]-Points[0]).GetSafeNormal();
	Patch.Distance=FVector::DotProduct(Patch.Normal,Points[0]);
	const FVector Along=AcEnvCellPatch::Along(Patch.Normal),Up=FVector::CrossProduct(Patch.Normal,Along);
	for (const FVector& Point : Points) { Patch.Outline.Emplace(FVector::DotProduct(Point,Along),FVector::DotProduct(Point,Up)); }
	return Patch;
}

static FAcEnvCell HiveTestCross(bool bRoof)
{
	FAcEnvCell Cell;
	Cell.ShapeKey=0x12345678; // deliberately unrelated to any reference shape
	Cell.Surfaces={bRoof?0x080004C9u:0x080004C6u};
	const TArray<TArray<FVector>> Faces={
		{{-5,-5,0},{0,-5,0},{5,0,0},{5,5,0},{0,5,0},{-5,0,0}},
		{{0,-5,0},{5,-5,3},{5,0,0}}, {{-5,0,0},{0,5,0},{-5,5,3}}};
	for (TArray<FVector> Points : Faces)
	{
		if (bRoof)
		{
			for (FVector& Point : Points) { Point.Z=3-Point.Z; }
			Algo::Reverse(Points);
		}
		Cell.Patches.Add(HiveTestPatch(Points));
	}
	const double Height=bRoof?3:6;
	const TArray<FBox> Bounds={FBox(FVector(-5,-5,0),FVector(-5,5,Height)),
		FBox(FVector(5,-5,0),FVector(5,5,Height)), FBox(FVector(-5,-5,0),FVector(5,-5,Height)),
		FBox(FVector(-5,5,0),FVector(5,5,Height)),FBox(FVector(-5,-5,bRoof?0:6),FVector(5,5,bRoof?0:6))};
	for (const FBox& Bound : Bounds)
	{
		FAcEnvCellPortal& Portal=Cell.Portals.AddDefaulted_GetRef(); Portal.bHasBounds=true; Portal.Min=Bound.Min; Portal.Max=Bound.Max;
	}
	Cell.AcRot=FQuat(FVector::UpVector,-UE_PI/2);
	Cell.AcPos=FVector(71,-37,bRoof?6:0);
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiHiveProfileTest,"AcBridge.OlthoiHive.ProfileAndPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiHiveProfileTest::RunTest(const FString&)
{
	using AcOlthoiHive::EProfile;
	FAcEnvCell Floor=HiveTestCross(false),Roof=HiveTestCross(true);
	TestEqual(TEXT("original cross floor geometry and actual finish"),AcOlthoiHive::Profile(Floor),EProfile::Cross);
	TestEqual(TEXT("original cross ceiling geometry and actual finish"),AcOlthoiHive::Profile(Roof),EProfile::CrossRoof);
	Floor.Portals.Last().OtherCell=2; Roof.Portals.Last().OtherCell=1;
	const auto Find=[&Floor,&Roof](uint16 Index)->const FAcEnvCell* { return Index==1?&Floor:Index==2?&Roof:nullptr; };
	TestEqual(TEXT("translated core has the same style"),AcOlthoiHive::Select(Floor,Find),FName(TEXT("Cross")));
	TestEqual(TEXT("ceiling follows its lower core"),AcOlthoiHive::Select(Roof,Find),FName(TEXT("CrossRoof")));
	Floor.AcRot=Roof.AcRot=FQuat(FVector::UpVector,.41);
	TestEqual(TEXT("rotated core is selected without world locators"),AcOlthoiHive::Select(Roof,Find),FName(TEXT("CrossRoof")));
	FAcEnvCell Other=Floor; Other.Surfaces[0]=0x08000245;
	TestEqual(TEXT("same shape with another finish stays native"),AcOlthoiHive::Profile(Other),EProfile::None);
	Other=Floor; Other.Patches[0].Outline[0].X-=1;
	TestEqual(TEXT("changed footprint stays native"),AcOlthoiHive::Profile(Other),EProfile::None);
	Other=Floor; Other.Patches[0].Distance=.2f;
	TestEqual(TEXT("changed floor height stays native"),AcOlthoiHive::Profile(Other),EProfile::None);
	Other=Floor; Other.Portals[0].Max.Z-=1;
	TestEqual(TEXT("changed opening stays native"),AcOlthoiHive::Profile(Other),EProfile::None);
	Other=Floor; Other.Portals.Reset();
	TestEqual(TEXT("missing install geometry keeps native presentation"),AcOlthoiHive::Profile(Other),EProfile::None);
	Other=Floor; Other.Surfaces.Insert(0x08000245,0);
	for (FAcEnvCellPatch& Patch : Other.Patches) { ++Patch.Slot; }
	TestEqual(TEXT("actual binding order is not a style selector"),AcOlthoiHive::Profile(Other),EProfile::Cross);
	Roof.AcPos.Z=8;
	TestTrue(TEXT("unsupported upper placement stays native"),AcOlthoiHive::Select(Roof,Find).IsNone());
	TestFalse(TEXT("missing content is never a complete replacement"),NewObject<UAcOlthoiHiveStyle>()->IsComplete());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiFlatCrownTest, "AcBridge.OlthoiHive.FlatCrown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiFlatCrownTest::RunTest(const FString&)
{
	FAcEnvCell Cap{};
	Cap.Surfaces = {0x080004C9u};
	Cap.Patches.Add(HiveTestPatch({{-5,-5,0}, {-5,5,0}, {5,5,0}, {5,-5,0}}));
	FAcEnvCellPortal& Portal = Cap.Portals.AddDefaulted_GetRef();
	Portal.bHasBounds = true;
	Portal.Min = FVector(-5, -5, 0);
	Portal.Max = FVector(5, 5, 0);
	Portal.OtherCell = 1;
	FAcEnvCell Room = HiveTestCross(false);
	FAcEnvCell Hall = HiveTestCross(false);
	Room.Portals[0].OtherCell = 2;
	const auto Find = [&](uint16 Index) -> const FAcEnvCell*
	{
		return Index == 1 ? &Room : Index == 2 ? &Hall : nullptr;
	};
	TestEqual(TEXT("ceiling over a hive room"), AcOlthoiHive::Select(Cap, Find), AcOlthoiHive::FlatCrown);
	Room.Surfaces[0] = 0x080004C8;
	TestEqual(TEXT("shared lining leading to a hive room"), AcOlthoiHive::Select(Cap, Find), AcOlthoiHive::FlatCrown);
	Room.Surfaces[0] = 0x08000174;
	TestTrue(TEXT("other style in the adjacent room"), AcOlthoiHive::Select(Cap, Find).IsNone());
	Room.Patches.Reset();
	TestEqual(TEXT("portal-only connector"), AcOlthoiHive::Select(Cap, Find), AcOlthoiHive::FlatCrown);
	Hall.Surfaces[0] = 0x08000174;
	Hall.Surfaces.Add(0x080004C6u);
	TestTrue(TEXT("unused hive slot cannot qualify a connector"), AcOlthoiHive::Select(Cap, Find).IsNone());
	Room = HiveTestCross(false);
	Cap.Surfaces[0] = 0x080003F8;
	TestTrue(TEXT("shared ceiling shape in an alternate finish"), AcOlthoiHive::Select(Cap, Find).IsNone());
	Cap.Surfaces[0] = 0x080004C9;
	Portal.Max.X -= 1;
	TestTrue(TEXT("different ceiling opening"), AcOlthoiHive::Select(Cap, Find).IsNone());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiHiveSavedTest,"AcBridge.OlthoiHive.SavedBundle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiHiveSavedTest::RunTest(const FString&)
{
	UAcOlthoiHiveStyle* Style=LoadObject<UAcOlthoiHiveStyle>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/DA_HiveStyle.DA_HiveStyle"));
	if (!TestNotNull(TEXT("saved style loads without preview helpers"),Style)) { return false; }
	TestTrue(TEXT("complete saved dependency bundle"),Style->IsComplete());
	int32 Pieces=0, Lights=0, Moving=0;
	for (const TCHAR* Base : {TEXT("CornerA"),TEXT("CornerB"),TEXT("CornerC"),TEXT("CornerD"),TEXT("Cross"),TEXT("MouthA"),TEXT("MouthB")})
	{
		for (bool bRoof : {false,true})
		{
			const FString Name=FString(Base)+(bRoof?TEXT("Roof"):TEXT(""));
			const FAcOlthoiHiveGroup* Group=Style->FindGroup(FName(*Name));
			if (!TestNotNull(*Name,Group)) { continue; }
			Pieces+=Group->Pieces.Num(); Lights+=Group->Lights.Num();
			for (const FAcOlthoiHiveLight& Light : Group->Lights)
			{
				if (bRoof)
				{
					TestEqual(TEXT("Roof growth keeps emission without a light emitter"), Light.Strength, 0.f);
				}
				if (Light.MotionIndex!=INDEX_NONE)
				{
					++Moving;
					TestEqual(TEXT("crown colony keeps its lower native driver frame"),Light.DriverOffset.Z,bRoof?-600.0:0.0);
				}
			}
		}
	}
	TestEqual(TEXT("accepted mesh bindings"),Pieces,101);
	TestEqual(TEXT("accepted light and glow controls"),Lights,24);
	TestEqual(TEXT("staggered moving colonies"),Moving,12);
	UAcOlthoiHiveStyle* Incomplete=DuplicateObject<UAcOlthoiHiveStyle>(Style,GetTransientPackage());
	FAcOlthoiHiveGroup* Mouth=Incomplete->Groups.FindByPredicate([](const FAcOlthoiHiveGroup& Group) { return Group.Name==TEXT("MouthA"); });
	if (Mouth)
	{
		Mouth->NativeFloor=nullptr;
		TestFalse(TEXT("missing partial-floor finish keeps the entire replacement native"),Incomplete->IsComplete());
	}
	return true;
}
#endif

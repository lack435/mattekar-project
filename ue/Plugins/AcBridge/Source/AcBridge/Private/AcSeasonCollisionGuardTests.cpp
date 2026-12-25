#include "AcSeasonCollisionGuard.h"

#include "AcPrimitiveDataSlots.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "../../AcClientCoreTests/DatTestFile.h"

#include <filesystem>
#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonCollisionGuardTest, "Mattekar.Seasons.CollisionGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Setup record in the layout AcCore::DecodeDatSetup reads: one part, no holding or connection points or
// placements, the given collision shapes, then the fixed tail (heights, spheres, lights, default ids).
static std::vector<uint8> MakeSetupRecord(uint32 SetupId, uint32 Part, uint32 Cylinders, uint32 Spheres)
{
	std::vector<uint8> Bytes;
	AcCoreTest::AppendWords(Bytes, {SetupId, 0, 1, Part, 0, 0, 0, Cylinders});
	Bytes.resize(Bytes.size() + Cylinders * 20);
	AcCoreTest::AppendWords(Bytes, {Spheres});
	Bytes.resize(Bytes.size() + Spheres * 16 + 18 * sizeof(uint32));
	return Bytes;
}

template<typename FieldType>
static void AppendGuardFields(std::vector<uint8>& Bytes, std::initializer_list<FieldType> Values)
{
	for (const FieldType Value : Values)
	{
		const size_t At = Bytes.size();
		Bytes.resize(At + sizeof(FieldType));
		FMemory::Memcpy(Bytes.data() + At, &Value, sizeof(FieldType));
	}
}

// One triangle in the layout AcCore::DecodeDatGfxObjDrawing reads whole; bPhysics adds a physics polygon and BSP leaf
// and sets flags bit 0.
static std::vector<uint8> MakeGuardGfxObjRecord(uint32 GfxObjId, bool bPhysics)
{
	constexpr uint32 Leaf = 0x4C454146; // 'LEAF'
	std::vector<uint8> Bytes;
	AppendGuardFields<uint32>(Bytes, {GfxObjId, bPhysics ? 3u : 2u});
	AppendGuardFields<uint8>(Bytes, {1}); // Packed surface count.
	AppendGuardFields<uint32>(Bytes, {0x08000001, 1, 3}); // Surface, position/normal/UV format, three vertices.
	for (uint16 Vertex = 0; Vertex < 3; ++Vertex)
	{
		AppendGuardFields<uint16>(Bytes, {Vertex, 1});
		AppendGuardFields<float>(Bytes, {Vertex == 1 ? 1.0f : 0.0f, Vertex == 2 ? 1.0f : 0.0f, 0, 0, 0, 1, 0, 0});
	}
	const auto AppendTriangle = [&Bytes]()
	{
		AppendGuardFields<uint8>(Bytes, {1}); // Packed polygon count.
		AppendGuardFields<uint16>(Bytes, {7});
		AppendGuardFields<uint8>(Bytes, {3, 0}); // Three corners, textured face.
		AppendGuardFields<uint32>(Bytes, {0}); // Front face only.
		AppendGuardFields<uint16>(Bytes, {0, 0, 0, 1, 2}); // Surface slots and vertices.
		AppendGuardFields<uint8>(Bytes, {0, 0, 0}); // Each vertex uses its first UV.
	};
	if (bPhysics)
	{
		AppendTriangle();
		AppendGuardFields<uint32>(Bytes, {Leaf, 0, 1}); // Solid physics leaf.
		AppendGuardFields<float>(Bytes, {0, 0, 0, 1});
		AppendGuardFields<uint32>(Bytes, {0}); // No leaf polygons.
	}
	AppendGuardFields<float>(Bytes, {0, 0, 0}); // Sort centre.
	AppendTriangle();
	AppendGuardFields<uint32>(Bytes, {Leaf, 0}); // Drawing BSP leaf.
	return Bytes;
}

static bool GuardRecordHasPhysics(const std::vector<uint8>& Record, uint32 GfxObjId)
{
	return AcSeasonCollisionGuard::GfxObjRecordHasPhysics(
		TConstArrayView<uint8>(Record.data(), Record.size()), GfxObjId);
}

bool FAcSeasonCollisionGuardTest::RunTest(const FString&)
{
	using namespace AcSeasonCollisionGuard;

	TestTrue(TEXT("a collision-free placement may vanish"), MayVanish(false));
	TestFalse(TEXT("a colliding placement never vanishes"), MayVanish(true));

	// Setup shapes: the retail world fern carries one sphere and no BSP; the lilies a flat cylinder.
	AcCore::FDatSetup Setup;
	Setup.Parts = {0x01000010};
	const auto NoPhysics = [](uint32) { return false; };
	TestFalse(TEXT("parts without a physics BSP and no shapes do not collide"), SetupCollides(Setup, NoPhysics));
	Setup.Spheres.push_back({});
	TestTrue(TEXT("a collision sphere collides"), SetupCollides(Setup, NoPhysics));
	Setup.Spheres.clear();
	Setup.Cylinders.push_back({});
	TestTrue(TEXT("a collision cylinder collides"), SetupCollides(Setup, NoPhysics));
	Setup.Cylinders.clear();
	TestTrue(TEXT("a part with a physics BSP collides"),
		SetupCollides(Setup, [](uint32 GfxObjId) { return GfxObjId == 0x01000010; }));
	Setup.Parts = {0x02000010};
	TestTrue(TEXT("a part that is not a GfxObj fails visible"), SetupCollides(Setup, NoPhysics));

	const std::vector<uint8> Physical = MakeGuardGfxObjRecord(0x01000011, true);
	const std::vector<uint8> DrawingOnly = MakeGuardGfxObjRecord(0x01000012, false);
	TestTrue(TEXT("GfxObj flag bit 0 is a physics BSP"), GuardRecordHasPhysics(Physical, 0x01000011));
	TestFalse(TEXT("a whole drawing-only GfxObj has no physics"), GuardRecordHasPhysics(DrawingOnly, 0x01000012));
	TestTrue(TEXT("an empty GfxObj record fails visible"), GuardRecordHasPhysics({}, 0x01000012));
	const std::vector<uint8> Header(DrawingOnly.begin(), DrawingOnly.begin() + 8);
	TestTrue(TEXT("a drawing-only header alone fails visible"), GuardRecordHasPhysics(Header, 0x01000012));
	const std::vector<uint8> Truncated(DrawingOnly.begin(), DrawingOnly.end() - 1);
	TestTrue(TEXT("a truncated GfxObj record fails visible"), GuardRecordHasPhysics(Truncated, 0x01000012));
	TestTrue(TEXT("a record for another id fails visible"), GuardRecordHasPhysics(DrawingOnly, 0x01000013));

	// Through a portal DAT, as the streamers ask it.
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };
	constexpr uint32 Fern = 0x02000101;
	constexpr uint32 Flower = 0x02000102;
	constexpr uint32 Boulder = 0x02000103;
	if (!TestFalse(TEXT("run with no server DAT overlay active"), AcCore::IsDatOverlayActive()) ||
		!TestTrue(TEXT("create the fixture directory"), Files.MakeDirectory(*Root, true)) ||
		!TestTrue(TEXT("write the fixture portal DAT"), AcCoreTest::WriteMovementDat(*(Root / TEXT("client_portal.dat")), {
			{Fern, MakeSetupRecord(Fern, 0x01000012, 0, 1)},
			{Flower, MakeSetupRecord(Flower, 0x01000012, 0, 0)},
			{Boulder, MakeSetupRecord(Boulder, 0x01000011, 0, 0)},
			{0x01000011, Physical},
			{0x01000012, DrawingOnly}})))
	{
		return false;
	}
	TestTrue(TEXT("a Setup with a collision sphere collides"), ModelCollidesIn(Root, Fern));
	TestFalse(TEXT("a drawing-only Setup does not collide"), ModelCollidesIn(Root, Flower));
	TestTrue(TEXT("a Setup over a physics part collides"), ModelCollidesIn(Root, Boulder));
	TestTrue(TEXT("a GfxObj model with a physics BSP collides"), ModelCollidesIn(Root, 0x01000011));
	TestFalse(TEXT("a drawing-only GfxObj model does not collide"), ModelCollidesIn(Root, 0x01000012));
	TestTrue(TEXT("a model missing from the DAT fails visible"), ModelCollidesIn(Root, 0x02000999));
	TestTrue(TEXT("no DATs fail visible"), ModelCollidesIn(FString(), Flower));

	// A server DAT overlay that patches collision onto a cached model in the same directory takes effect.
	ON_SCOPE_EXIT { AcCore::DeactivateDatOverlay(); };
	const std::vector<uint8> PatchedFlower = MakeSetupRecord(Flower, 0x01000012, 0, 1);
	if (TestTrue(TEXT("activate a server overlay over the fixture"), AcCore::ActivateDatOverlay(
		std::filesystem::path(*(Root / TEXT("Overlay"))), "guard-fixture", std::filesystem::path(*Root))))
	{
		TestFalse(TEXT("the unpatched flower still does not collide"), ModelCollidesIn(Root, Flower));
		TestTrue(TEXT("the server patches a sphere onto the flower"), AcCore::StoreDatOverlayRecord(
			AcCore::EDatOverlayFile::Portal, Flower, 1, false, PatchedFlower.data(), PatchedFlower.size()));
		TestTrue(TEXT("the patched flower collides"), ModelCollidesIn(Root, Flower));
		AcCore::DeactivateDatOverlay();
		TestFalse(TEXT("without the overlay the flower is the installed one again"), ModelCollidesIn(Root, Flower));
	}

	// The permission a seasonal material reads: unset keeps the placement, the guard writes the rest.
	TStrongObjectPtr<UStaticMeshComponent> Component(NewObject<UStaticMeshComponent>());
	const auto Permission = [&Component]()
	{
		const TArray<float>& Data = Component->GetCustomPrimitiveData().Data;
		return Data.IsValidIndex(AcPrimitiveDataSlots::SeasonVanishAllowed) ? Data[AcPrimitiveDataSlots::SeasonVanishAllowed] : 0.0f;
	};
	TestEqual(TEXT("an unasked component keeps its placement"), Permission(), 0.0f);
	BindVanishPermission(*Component, MayVanish(ModelCollidesIn(Root, Flower)));
	TestEqual(TEXT("collision-free scenery may be retired"), Permission(), 1.0f);
	BindVanishPermission(*Component, MayVanish(ModelCollidesIn(Root, Fern)));
	TestEqual(TEXT("colliding scenery is kept"), Permission(), 0.0f);

	// A seasonal swap must land on something drawn.
	TStrongObjectPtr<UStaticMesh> Empty(NewObject<UStaticMesh>());
	TestFalse(TEXT("an empty mesh is not a visible replacement"), IsVisibleReplacement(*Empty));
	if (UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")))
	{
		TestTrue(TEXT("a built mesh is a visible replacement"), IsVisibleReplacement(*Cube));
	}
	return true;
}
#endif

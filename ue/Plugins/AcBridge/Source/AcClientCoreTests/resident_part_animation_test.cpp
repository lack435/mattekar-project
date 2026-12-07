#include "../AcClientCore/Private/AcCore/AcPlayerMovementDat.h"
#include "DatTestFile.h"

#include <cassert>
#include <cstring>
#include <random>

static void AppendFloat(std::vector<uint8_t>& Bytes, float Value)
{
	uint32_t Bits = 0;
	std::memcpy(&Bits, &Value, sizeof(Bits));
	AcCoreTest::AppendWords(Bytes, {Bits});
}

static std::vector<uint8_t> MakeWall(uint32_t Id)
{
	using AcCoreTest::AppendWords;
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {Id, 1});
	Bytes.push_back(0); // No surfaces.
	AppendWords(Bytes, {1, 4}); // Four vertices with no texture coordinates.
	const AcCore::FDatVector Vertices[] = {{0.3f, -3, 0}, {0.3f, 3, 0}, {0.3f, 3, 2}, {0.3f, -3, 2}};
	for (uint32_t Index = 0; Index < 4; ++Index)
	{
		AppendWords(Bytes, {Index + 1});
		AppendFloat(Bytes, Vertices[Index].X);
		AppendFloat(Bytes, Vertices[Index].Y);
		AppendFloat(Bytes, Vertices[Index].Z);
		AppendWords(Bytes, {0, 0, 0});
	}
	Bytes.push_back(1); // One polygon.
	Bytes.insert(Bytes.end(), {1, 0, 4, 4}); // ID, point count and no UVs.
	AppendWords(Bytes, {1, 0, 0x00020001, 0x00040003});
	AppendWords(Bytes, {0x4C454146, 0, 0}); // Single nonsolid BSP leaf.
	AppendFloat(Bytes, 0.3f);
	AppendFloat(Bytes, 0.0f);
	AppendFloat(Bytes, 1.0f);
	AppendFloat(Bytes, 5.0f);
	AppendWords(Bytes, {1});
	Bytes.insert(Bytes.end(), {1, 0});
	AppendWords(Bytes, {0, 0, 0}); // Sorting center.
	return Bytes;
}

static std::vector<uint8_t> MakeAnimation(uint32_t Id)
{
	using AcCoreTest::AppendWords;
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {Id, 0, 1, 3}); // One part, three frames.
	for (float Offset : {0.0f, 0.3f, 0.0f})
	{
		AppendFloat(Bytes, Offset);
		AppendWords(Bytes, {0, 0, 0x3F800000, 0, 0, 0, 0}); // Y, Z, identity rotation, no hooks.
	}
	return Bytes;
}

int main()
{
	using namespace AcCore;
	using AcCoreTest::AppendWords;
	using AcCoreTest::WriteMovementDat;
	constexpr uint32_t GfxObjId = 0x01000001;
	constexpr uint32_t AnimationId = 0x03000001;
	constexpr uint32_t ObjectId = 0x80000001;
	constexpr uint32_t LandCell = 0x11220001;
	constexpr uint32_t LandId = 0x1122FFFF;
	constexpr uint32_t RegionId = 0x13000000;
	constexpr uint32_t VitalTableId = 0x0E000003;
	constexpr uint32_t SkillTableId = 0x0E000004;
	constexpr uint32_t ExperienceTableId = 0x0E000018;
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-resident-animation-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	const std::filesystem::path PortalPath = Folder / "client_portal.dat";
	const std::filesystem::path CellPath = Folder / "client_cell_1.dat";
	std::map<uint32_t, std::vector<uint8_t>> Portal{
		{GfxObjId, MakeWall(GfxObjId)}, {AnimationId, MakeAnimation(AnimationId)},
		{RegionId, {}}, {VitalTableId, {}}, {SkillTableId, {}}, {ExperienceTableId, {}}};
	AppendWords(Portal[RegionId], {RegionId, 1, 3, 0});
	Portal[RegionId].resize(16 + 32 + 256 * 4);
	AppendWords(Portal[VitalTableId], {VitalTableId});
	Portal[VitalTableId].resize(4 + 18 * 4);
	AppendWords(Portal[SkillTableId], {SkillTableId, 0});
	AppendWords(Portal[ExperienceTableId], {ExperienceTableId});
	Portal[ExperienceTableId].resize(4 + 12 * 4);
	std::vector<uint8_t> Land;
	AppendWords(Land, {LandId, 0});
	Land.resize(252);
	WriteMovementDat(PortalPath, Portal);
	WriteMovementDat(CellPath, {{LandId, Land}});

	{
		FPlayerMovementDat Dat;
		assert(Dat.Open(Folder) && Dat.PrepareCell(LandCell));
		const FSphereTransitionWorld& World = Dat.GetWorld();

		FSphereTransitionInput Input{};
		Input.Start = {LandCell, {6.15f, 2, 0.5f}};
		Input.Target = {LandCell, {5.85f, 2, 0.5f}};
		Input.Sphere = {{0, 0, 0.4f}, 0.4f};

		FCreateObject Door{};
		Door.Physics.Flags = PhysicsDescFlags::HasPosition;
		Door.Physics.State = ObjectPhysics::HasPhysicsBsp;
		Door.Physics.SetupId = GfxObjId;
		Door.Physics.Position = {LandCell, {5, 2, 0}, {1, 0, 0, 0}};
		Dat.ObserveObject(ObjectId, &Door);
		assert(Dat.FlushCollisionRows(LandCell));
		assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);

		FMotionCursor Held{{AnimationId, 0, 2, 0.0f}, 0.75, true};
		Dat.ObserveObject(ObjectId, &Door, nullptr, &Held);
		assert(!Dat.FlushCollisionRows(LandCell));
		assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);

		Held.Frame = 1.75;
		Dat.ObserveObject(ObjectId, &Door, nullptr, &Held);
		assert(!Dat.FlushCollisionRows(LandCell)); // The frame update preserves the saved slide.
		const FSphereTransitionResult Blocked = World.Sweep(Input);
		assert(Blocked.bSucceeded && Blocked.Position.Origin.X == Input.Start.Origin.X);

		Door.Physics.State |= ObjectPhysics::Ethereal;
		Dat.ObserveObject(ObjectId, &Door, nullptr, &Held);
		assert(Dat.FlushCollisionRows(LandCell));
		assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
	}
	assert(std::filesystem::remove(PortalPath));
	assert(std::filesystem::remove(CellPath));
	assert(std::filesystem::remove(Folder));
}

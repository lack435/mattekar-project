#include "DatTestFile.h"
#include "DatInterpretedCombat.h"
#include "DatPlayerMovementEnchantments.h"
#include "DatPlayerTeleport.h"
#include "DatNativeRemoteResidency.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcPhysicsShadow.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcSmartBoxFrame.h"
#include "../AcClientCore/Private/AcCore/AcDatReader.h"
#include "../AcClientCore/Private/AcCore/AcPlayerMovementDat.h"
#include "../AcClientCore/Private/AcCore/AcResidentObjectCollision.h"
#include "../../../../../shared/include/ac_physics_shadow_samples.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <random>
#include <string>

using AcCore::FDatContainer;
using AcCore::FDatEntry;
using AcCoreTest::AddEntry;
using AcCoreTest::AppendChain;
using AcCoreTest::AppendWords;
using AcCoreTest::BlockSize;
using AcCoreTest::DirectorySize;
using AcCoreTest::MakeUnposedAnimation;
using AcCoreTest::PutWord;
using AcCoreTest::WriteFile;
using AcCoreTest::WriteMovementDat;

static void AddCompressed(std::vector<uint8_t>& File, std::vector<uint8_t>& Node, uint32_t Id, uint32_t Size,
	std::initializer_list<uint8_t> Stream)
{
	std::vector<uint8_t> Record(4);
	PutWord(Record, 0, Size);
	Record.insert(Record.end(), Stream);
	const uint32_t Offset = AppendChain(File, Record);
	AddEntry(Node, Id - 40, 1, Id, Offset, static_cast<uint32_t>(Record.size()));
}

static void ObserveShadow(AcCore::FPhysicsShadow& Shadow, std::initializer_list<uint32_t> Words, double Time = 1.0)
{
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, Words);
	Shadow.Observe(Bytes.data(), Bytes.size(), Time);
}

static void CheckQualityTables(const std::filesystem::path& Path)
{
	constexpr uint32_t VitalRecord = 0x0e000003u;
	constexpr uint32_t SkillRecord = 0x0e000004u;
	constexpr uint32_t ExperienceRecord = 0x0e000018u;
	std::vector<uint8_t> Vitals;
	AppendWords(Vitals, {VitalRecord, 0, 1, 0, 2, 2, 0, 0, 1, 0, 1, 2, 0, 0, 1, 0, 1, 6, 0});
	std::vector<uint8_t> Skills;
	AppendWords(Skills, {SkillRecord, 0x00070001u, 44});
	Skills.insert(Skills.end(), {5, 0, 'T', 'e', 's', 't', 's', 0xa5, 1, 0, 'X', 0xa5});
	AppendWords(Skills, {0, 6, 6, 1, 0, 2, 1, 2, 3, 2, 1, 2, 0, 0, 0, 0, 0, 0});
	std::vector<uint8_t> Experience;
	AppendWords(Experience, {ExperienceRecord, 0, 1, 2, 2, 1, 0, 0, 10,
		0, 200, 400, 0, 100, 300, 0, 0, 450, 1, 1, 2});

	AcCore::FQualityTables Tables{};
	for (bool bTruncateSkill : {false, true})
	{
		if (bTruncateSkill)
		{
			Skills.pop_back();
		}
		std::vector<uint8_t> File(BlockSize);
		PutWord(File, 0x140, 0x5442);
		PutWord(File, 0x144, BlockSize);
		std::vector<uint8_t> Directory(DirectorySize);
		PutWord(Directory, 248, 3);
		AddEntry(Directory, 0, 0, VitalRecord, AppendChain(File, Vitals), static_cast<uint32_t>(Vitals.size()));
		AddEntry(Directory, 1, 0, SkillRecord, AppendChain(File, Skills), static_cast<uint32_t>(Skills.size()));
		AddEntry(Directory, 2, 0, ExperienceRecord, AppendChain(File, Experience), static_cast<uint32_t>(Experience.size()));
		const uint32_t Root = AppendChain(File, Directory);
		PutWord(File, 0x160, Root);
		WriteFile(Path, File);

		FDatContainer Dat;
		assert(Dat.Open(Path));
		assert(AcCore::LoadQualityTables(Dat, Tables) == !bTruncateSkill);
		if (bTruncateSkill)
		{
			assert(Tables.Skills.empty() && Tables.TrainedExperience.empty());
			assert(Tables.VitalFormulas[0].Divisor == 0);
			continue;
		}
		assert(Tables.VitalFormulas[0].Divisor == 2 && Tables.VitalFormulas[2].FirstAttribute == 6);
		const AcCore::FSkillFormula& Skill = Tables.Skills.at(44);
		assert(Skill.Name == "X" && Skill.MinimumClass == 2 && Skill.Formula.SecondFactor == 3 && Skill.Formula.Divisor == 2);
		assert((Tables.TrainedExperience == std::vector<uint32_t>{0, 200, 400}));
		assert((Tables.SpecializedExperience == std::vector<uint32_t>{0, 100, 300}));
		assert((Tables.CharacterLevelExperience == std::vector<uint64_t>{0, 0x1000001c2ull}));
	}
}

static void CheckArchive(const std::filesystem::path& Path)
{
	std::vector<uint8_t> File(BlockSize);
	PutWord(File, 0x140, 0x5442);
	PutWord(File, 0x144, BlockSize);
	std::vector<uint8_t> Raw(701);
	for (size_t Index = 0; Index < Raw.size(); ++Index)
	{
		Raw[Index] = static_cast<uint8_t>(Index);
	}
	const uint32_t RawOffset = AppendChain(File, Raw);

	std::vector<uint8_t> Left(DirectorySize);
	PutWord(Left, 248, 1);
	AddEntry(Left, 0, 6 << 16, 5, RawOffset, static_cast<uint32_t>(Raw.size()));
	const uint32_t LeftOffset = AppendChain(File, Left);

	std::vector<uint8_t> Right(DirectorySize);
	PutWord(Right, 248, 4);
	// zlib streams for synthetic data generated with stored, fixed, and dynamic blocks.
	AddCompressed(File, Right, 40, 3, {0x78, 0x01, 0x01, 3, 0, 0xFC, 0xFF, 'a', 'b', 'c', 0x02, 0x4D, 0x01, 0x27});
	AddCompressed(File, Right, 41, 150,
		{0x78, 0x9C, 0x73, 0x74, 0x72, 0x76, 0x1C, 0x7C, 0x08, 0x00, 0x68, 0x91, 0x26, 0xAD});
	AddCompressed(File, Right, 42, 5245,
		{0x78, 0x9C, 0xED, 0xCA, 0xC5, 0x0D, 0x80, 0x40, 0x14, 0x40, 0xC1, 0x8F, 0x3B, 0xBB, 0xB8, 0xBB,
			0xF5, 0xDF, 0x21, 0x65, 0x10, 0x92, 0x77, 0x99, 0xD3, 0x88, 0x61, 0x5A, 0xB6, 0xE3, 0x7A, 0x7E,
			0x10, 0x46, 0x71, 0x92, 0x2A, 0x9D, 0xE5, 0x45, 0x59, 0xD5, 0x4D, 0xDB, 0xF5, 0xC3, 0x38, 0xCD,
			0xCB, 0xBA, 0xED, 0xC7, 0x79, 0xDD, 0x8F, 0xF0, 0x78, 0x3C, 0x1E, 0x8F, 0xC7, 0xE3, 0xF1, 0x78,
			0x3C, 0x1E, 0x8F, 0xC7, 0xE3, 0xF1, 0x78, 0x5F, 0x3D, 0xF8, 0x27, 0x2F, 0x45, 0x8F, 0x71, 0x2A});
	AddCompressed(File, Right, 43, 3, {0x78, 0x01, 0x01, 3, 0, 0xFC, 0xFF, 'a', 'b', 'c', 0, 0, 0, 0});
	const uint32_t RightOffset = AppendChain(File, Right);

	std::vector<uint8_t> Root(DirectorySize);
	PutWord(Root, 0, LeftOffset);
	PutWord(Root, 4, RightOffset);
	PutWord(Root, 248, 1);
	AddEntry(Root, 0, 0, 30, 0, 0);
	const uint32_t RootOffset = AppendChain(File, Root);
	PutWord(File, 0x160, RootOffset);
	WriteFile(Path, File);
	{
		FDatContainer Dat;
		assert(Dat.Open(Path));
		assert((Dat.GetIds() == std::vector<uint32_t>{5, 30, 40, 41, 42, 43}));
		assert(!Dat.FindEntry(6));
		const FDatEntry& Entry = *Dat.FindEntry(5);
		assert(Entry.Version == 6 && Entry.Date == 42 && Entry.Iteration == 9 && !Entry.bIsCompressed);
		std::vector<uint8_t> Bytes;
		assert(Dat.ReadBytes(5, Bytes) && Bytes == Raw);
		assert(Dat.ReadBytes(30, Bytes) && Bytes.empty());
		assert(Dat.FindEntry(40)->bIsCompressed && Dat.ReadBytes(40, Bytes));
		assert((Bytes == std::vector<uint8_t>{'a', 'b', 'c'}));
		assert(Dat.ReadBytes(41, Bytes) && Bytes.size() == 150);
		const std::array<uint8_t, 3> Pattern{'A', 'B', 'C'};
		for (size_t Index = 0; Index < Bytes.size(); ++Index)
		{
			assert(Bytes[Index] == Pattern[Index % Pattern.size()]);
		}
		assert(Dat.ReadBytes(42, Bytes) && Bytes.size() == 5245);
		for (size_t Index = 0; Index < Bytes.size(); ++Index)
		{
			assert(Bytes[Index] == (Index < 4800 ? Index % 40 : (Index - 4800) % 5));
		}
		assert(!Dat.ReadBytes(43, Bytes) && Bytes.empty());
		assert(!Dat.ReadBytes(6, Bytes) && Bytes.empty());
		// A search finds a record in either child and the root without indexing the directory.
		assert(FDatContainer::ReadInstalledRecord(Path, 5, Bytes) && Bytes == Raw);
		assert(FDatContainer::ReadInstalledRecord(Path, 30, Bytes) && Bytes.empty());
		assert(FDatContainer::ReadInstalledRecord(Path, 40, Bytes) && (Bytes == std::vector<uint8_t>{'a', 'b', 'c'}));
		assert(!FDatContainer::ReadInstalledRecord(Path, 6, Bytes) && !FDatContainer::ReadInstalledRecord(Path, 44, Bytes));
	}

	// #7538: some DAT tools write a leaf's child slots as 0xCDCDCDCD (MSVC debug fill) instead of zero.
	// The leaf's entries still load; slots pointing outside the file are skipped. A node's payload starts
	// after its block's 4-byte next pointer, so LeftOffset + 4 and + 8 are child slots 0 and 1: a nonzero
	// slot 0 makes the reader treat the leaf as an interior node and visit those slots.
	PutWord(File, LeftOffset + 4, 0xCDCDCDCDu);
	PutWord(File, LeftOffset + 8, 0xCDCDCDCDu);
	WriteFile(Path, File);
	{
		FDatContainer Dat;
		assert(Dat.Open(Path));
		assert((Dat.GetIds() == std::vector<uint32_t>{5, 30, 40, 41, 42, 43}));
		std::vector<uint8_t> Bytes;
		assert(Dat.ReadBytes(5, Bytes) && Bytes == Raw);
	}
	PutWord(File, LeftOffset + 4, 0);
	PutWord(File, LeftOffset + 8, 0);

	PutWord(File, RawOffset, 0x80000000 | (RawOffset + BlockSize)); // Free-list marker.
	WriteFile(Path, File);
	{
		FDatContainer Dat;
		std::vector<uint8_t> Bytes{42};
		assert(Dat.Open(Path));
		assert(!Dat.ReadBytes(5, Bytes) && Bytes.empty());
	}
	PutWord(File, RootOffset + 4, RootOffset); // The first child points back to the root.
	WriteFile(Path, File);
	FDatContainer Dat;
	assert(!Dat.Open(Path) && Dat.GetIds().empty());
}

static std::vector<uint8_t> MakeCylinderSetup(uint32_t Id)
{
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {Id, 0, 0, 0, 0, 0});
	AppendWords(Bytes, {1, 0, 0, 0, 0x3F000000, 0x40400000}); // Half-metre radius, 3 m tall.
	AppendWords(Bytes, {0, 0, 0, 0, 0}); // No spheres, body dimensions.
	AppendWords(Bytes, {0, 0, 0, 0x3F000000, 0, 0, 0, 0}); // Sorting and selection bounds.
	AppendWords(Bytes, {0, 0, 0, 0, 0, 0}); // Lights and defaults.
	return Bytes;
}

static void AppendFloats(std::vector<uint8_t>& Bytes, std::initializer_list<float> Values)
{
	for (float Value : Values)
	{
		uint32_t Word = 0;
		std::memcpy(&Word, &Value, sizeof(Word));
		AppendWords(Bytes, {Word});
	}
}

static void CheckGeneratedScenery(const std::filesystem::path& Folder)
{
	using namespace AcCore;
	constexpr uint32_t RegionId = 0x13000000;
	constexpr uint32_t SetupId = 0x020012FD;
	constexpr uint32_t SceneId = 0x120002BC;
	constexpr uint32_t LandId = 0x0602FFFF;
	constexpr uint32_t ContactCell = 0x0602002F;
	constexpr size_t SceneVertex = 9 * 6 + 7;

	std::vector<uint8_t> Region;
	AppendWords(Region, {RegionId, 1, 3, 0});
	Region.resize(16 + 32);
	AppendFloats(Region, {22.0f, 24.0f});
	Region.resize(16 + 32 + 256 * 4);
	Region.resize(Region.size() + 9 * 4); // GameTime scalars, empty name and lists.
	AppendWords(Region, {2, 1, 0, 1, SceneId, 5});
	Region.resize(Region.size() + 4 * 12); // Four terrain types with no scenes.
	AppendWords(Region, {0, 0, 7, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, 0});

	const auto MakeScene = [=](float MinSlope)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, {SceneId, 1, SetupId});
		AppendFloats(Bytes, {-11.22f, -10.5f, 0, 1, 0, 0, 0, 0.3f, 22.5f, 6.48f, 0.7f, 3, 360, MinSlope, 1});
		AppendWords(Bytes, {0, 0, 0});
		return Bytes;
	};
	std::vector<uint8_t> Land;
	AppendWords(Land, {LandId, 0});
	Land.resize(252);
	Land[8 + 2 * SceneVertex] = 0x10;
	Land[9 + 2 * SceneVertex] = 0x30;
	for (size_t X = 0; X < 9; ++X)
	{
		for (size_t Y = 7; Y < 9; ++Y)
		{
			Land[8 + 2 * 81 + 9 * X + Y] = 1;
		}
	}

	FDatReader RegionReader(Region.data(), Region.size());
	std::array<float, 256> Heights{};
	FDatSceneryLookup Lookup;
	std::vector<FDatAmbientProfile> Ambient;
	FDatLandBlock Block;
	assert(ReadDatRegionHeights(RegionReader, Heights) && ReadDatSceneryLookup(RegionReader, Lookup, Ambient));
	assert(Ambient.empty());
	assert(DecodeDatLandBlock(Land.data(), Land.size(), Block));
	const std::vector<uint8_t> SceneBytes = MakeScene(0.8660254f);
	FDatSceneryScene Scene;
	assert(DecodeDatSceneryScene(SceneBytes.data(), SceneBytes.size(), Scene));
	const std::vector<FDatSceneryPlacement> Placements = GenerateDatScenery(Block, Heights, {}, Lookup,
		[&](uint32_t Id) -> const FDatSceneryScene& { assert(Id == SceneId); return Scene; });
	assert(Placements.size() == 1);
	const FDatSceneryPlacement& Tree = Placements.front();
	const FDatFrame& Frame = Tree.Object.Position;
	assert(Tree.CellId == ContactCell && Tree.Object.Id == SetupId);
	assert(std::abs(Frame.Origin.X - 139.457f) < 0.00002f);
	assert(std::abs(Frame.Origin.Y - 160.72156f) < 0.00002f);
	assert(std::abs(Frame.Origin.Z - 23.393463f) < 0.00002f);
	assert(std::abs(Tree.Scale - 1.0518113f) < 0.000001f);
	assert(std::abs(std::abs(Frame.W) - 0.66427773f) < 0.000001f);
	assert(std::abs(std::abs(Frame.Z) - 0.7474859f) < 0.000001f && Frame.W * Frame.Z < 0);

	std::vector<uint8_t> Setup;
	AppendWords(Setup, {SetupId, 0, 0, 0, 0, 0, 1});
	AppendFloats(Setup, {0.138559f, -0.1f, -1.68269f, 1.4f, 16.746f});
	Setup.resize(Setup.size() + (5 + 8 + 6) * 4); // No other collision shapes or defaults.
	std::map<uint32_t, std::vector<uint8_t>> Portal{{RegionId, Region}, {SceneId, SceneBytes}, {SetupId, Setup},
		{0x0E000003u, {}}, {0x0E000004u, {}}, {0x0E000018u, {}}};
	AppendWords(Portal[0x0E000003u], {0x0E000003u});
	Portal[0x0E000003u].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004u], {0x0E000004u, 0});
	AppendWords(Portal[0x0E000018u], {0x0E000018u});
	Portal[0x0E000018u].resize(4 + 12 * 4);
	const std::filesystem::path PortalPath = Folder / "client_portal.dat";
	WriteMovementDat(Folder / "client_cell_1.dat", {{LandId, Land}});

	FSphereTransitionInput Input{};
	// Use the recorded horizontal step above the terrain to isolate the cylinder.
	Input.Start = {ContactCell, {141.254547119f, 160, 24.33833313f}};
	Input.Target = {ContactCell, {141.137878418f, 160, 24.33833313f}};
	Input.Sphere = {{0, 0, 0.475f}, 0.48f};
	FSphereTransitionWorld Reference(Heights);
	Reference.AddLandBlock(Block);
	FTransitionCollisionObject Cylinder{};
	Cylinder.CellId = ContactCell;
	Cylinder.Position = {{139.457f, 160.72156f, 23.393463f}, 0.66427773f, 0, 0, -0.7474859f};
	Cylinder.Scale = 1.0518113f;
	Cylinder.Cylinders.push_back({{0.138559f, -0.1f, -1.68269f}, 1.4f, 16.746f});
	Cylinder.bStatic = true;
	Reference.SetCollisionObjects(ContactCell, {Cylinder});
	const FSphereTransitionResult Expected = Reference.Sweep(Input);
	assert(Expected.SlidingNormal);
	{
		WriteMovementDat(PortalPath, Portal);
		FPlayerMovementDat World;
		assert(World.Open(Folder) && World.PrepareCell(ContactCell));
		const FSphereTransitionResult Deflected = World.GetWorld().Sweep(Input);
		assert(Deflected.SlidingNormal);
		assert(std::abs(Deflected.Position.Origin.X - Expected.Position.Origin.X) < 0.00002f);
		assert(std::abs(Deflected.Position.Origin.Y - Expected.Position.Origin.Y) < 0.00002f);
		assert(std::abs(Deflected.Position.Origin.Z - Expected.Position.Origin.Z) < 0.00002f);
	}
	{
		Portal[SceneId] = MakeScene(1.0f);
		WriteMovementDat(PortalPath, Portal);
		FPlayerMovementDat World;
		assert(World.Open(Folder) && World.PrepareCell(ContactCell));
		Reference.SetCollisionObjects(ContactCell, {});
		const FSphereTransitionResult NoTree = Reference.Sweep(Input);
		const FSphereTransitionResult Clear = World.GetWorld().Sweep(Input);
		assert(NoTree.Position.Origin.X == Input.Target.Origin.X &&
			Expected.Position.Origin.X != NoTree.Position.Origin.X);
		assert(Clear.Position.Origin.X == NoTree.Position.Origin.X &&
			Clear.Position.Origin.Y == NoTree.Position.Origin.Y && Clear.Position.Origin.Z == NoTree.Position.Origin.Z);
	}
	{
		const uint32_t LandInfoId = LandId - 1;
		assert(ActivateDatOverlay(Folder / "overlay", "movement_fixture", Folder));
		assert(PurgeDatOverlayRecord(EDatOverlayFile::Cell, LandId, 1));
		EnableWorldDatRequests(true);
		FPlayerMovementDat World;
		assert(World.Open(Folder) && !World.PrepareCell(ContactCell) && !World.PrepareCell(ContactCell));
		const std::vector<FDddWorldRequest> Requests = TakeWorldDatRequests();
		assert(Requests.size() == 1 && Requests[0].Id == LandId && Requests[0].Type == EWorldDatRecordType::LandBlock);
		assert(TakeWorldDatRequests().empty());
		// ACE sends the landblock info before the landblock. Both arrive after the physics reader opened.
		const uint64_t Stamp = GetDatOverlayFileStamp(EDatOverlayFile::Cell);
		FDddData Info;
		Info.DatFileStamp = Stamp;
		Info.DataType = 2;
		Info.DataId = LandInfoId;
		AppendWords(Info.Contents, {LandInfoId, 0, 0, 0x10000u, 1, ContactCell, 0x79123401u});
		assert(StoreDatDownload(Info) && !World.PrepareCell(ContactCell));
		FDddData Landblock;
		Landblock.DatFileStamp = Stamp;
		Landblock.DataType = 1;
		Landblock.DataId = LandId;
		Landblock.Contents = Land;
		PutWord(Landblock.Contents, 4, 1);
		assert(StoreDatDownload(Landblock) && World.PrepareCell(ContactCell));
		assert(World.GetWorld().FindLandBlock(LandId)->bHasObjects && TakeWorldDatRequests().empty());
		std::vector<uint8_t> Bytes;
		assert(ReadWorldDatOverlayRecord(LandInfoId, Bytes) == EDatOverlayRecord::Available && Bytes == Info.Contents);
		DeactivateDatOverlay();
	}
	assert(std::filesystem::remove_all(Folder / "overlay") > 0);
	assert(std::filesystem::remove(PortalPath));
	assert(std::filesystem::remove(Folder / "client_cell_1.dat"));
}

static void CheckRecordedRunHandoff(const std::filesystem::path& Folder, const AcCore::FShadowState& World,
	uint32_t ExpectedForward)
{
	using namespace AcCore;
	FPlayerMovement Movement;
	assert(Movement.Open(Folder, true));
	Movement.Advance(World, 1.0);
	assert(Movement.GetSnapshot().bGrounded);

	constexpr bool RunByDefault = true;
	FPlayerMovementInput Input{};
	Input.bEnabled = true;
	Input.bRun = true;
	Movement.ApplyRecordedInput(Input, 1.1, RunByDefault, true);
	Input.bRun = false;
	Movement.ApplyRecordedInput(Input, 1.2, RunByDefault, true);
	assert(Movement.GetSnapshot().Movement.Forward.Command == MotionCommand::Ready);

	// As at the tavern, a press during takeover restores Run as Default.
	// A heading call at the same timestamp leaves that gait in effect.
	Input.Forward = 1;
	Movement.ApplyRecordedInput(Input, 1.2, RunByDefault, false);
	assert(Movement.GetSnapshot().Movement.Forward.Command == ExpectedForward);
	Input.Heading = 97.1233f;
	Movement.ApplyRecordedInput(Input, 1.2, RunByDefault, false);
	assert(Movement.GetSnapshot().Movement.Forward.Command == ExpectedForward);
	assert(Movement.GetSnapshot().Position.Rotation.Z != 0.0f);

	Input.Heading.reset();
	Movement.ApplyRecordedInput(Input, 1.22, RunByDefault, true);
	assert(Movement.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);
}

static void CheckResidentPatrolStartup(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
	uint32_t WalkAnimation)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t PatrollerId = 0x80000001u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Twelve = 0x41400000u;
	constexpr uint32_t Eighteen = 0x41900000u;
	constexpr uint32_t MoveToPosition = 0x003D0007u;
	constexpr uint32_t MayWalkTowards = 0x201u;
	constexpr uint32_t PositionFlags = PositionPackFlags::HasContact |
		PositionPackFlags::NoRotationX | PositionPackFlags::NoRotationY | PositionPackFlags::NoRotationZ;
	constexpr uint32_t Walking = 0x003D0005u;
	constexpr uint32_t Ready = 0x003D0003u;

	struct FStartupCase
	{
		bool bDescriptionMove;
		uint32_t TeleportStamp;
		bool bNewerMovement = false;
	};
	const FStartupCase Cases[] = {{false, 0}, {true, 0}, {false, 1}, {false, 0, true}};
	for (const FStartupCase& Case : Cases)
	{
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		const std::initializer_list<uint32_t> MoveWords = {MoveToPosition, CellId, Twelve, Eighteen,
			0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One};
		const uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
		std::vector<uint8_t> Create;
		AppendWords(Create, {CreateObjectMessageType, PatrollerId, 0x11,
			PositionAndSetup | (Case.bDescriptionMove ? PhysicsDescFlags::HasMovement : 0u), 0x400});
		if (Case.bDescriptionMove)
		{
			AppendWords(Create, {static_cast<uint32_t>(MoveWords.size() * sizeof(uint32_t))});
			AppendWords(Create, MoveWords);
			AppendWords(Create, {0}); // Autonomous movement.
		}
		AppendWords(Create, {CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Shadow.Observe(Create.data(), Create.size(), 1.0);
		if (Case.bDescriptionMove)
		{
			// A same-instance refresh without movement retains the deferred command.
			ObserveShadow(Shadow, {CreateObjectMessageType, PatrollerId, 0x11, PositionAndSetup,
				0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		}
		else
		{
			std::vector<uint8_t> Motion;
			AppendWords(Motion, {UpdateMotionMessageType, PatrollerId, 0x00010001u, 0});
			AppendWords(Motion, MoveWords);
			Shadow.Observe(Motion.data(), Motion.size(), 1.0);
		}
		ObserveShadow(Shadow, {UpdatePositionMessageType, PatrollerId, PositionFlags, CellId, Twelve, Ten, 0, One,
			0x00010001u, Case.TeleportStamp});
		assert(!Shadow.FindPose(PatrollerId));

		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		AcPhysicsShadowStartupObject Startup{};
		Startup.update_time = 1.0;
		Startup.playback_framerate = 30.0f;
		Startup.object.object_id = PatrollerId;
		Startup.object.cell_id = CellId;
		Startup.object.x = 12.0f;
		Startup.object.y = 11.0f;
		Startup.object.z = 0.005f;
		Startup.object.state_flags = AC_PHYSICS_SHADOW_RESOLVED_CELL | AC_PHYSICS_SHADOW_CONTACT |
			AC_PHYSICS_SHADOW_WALKABLE;
		Startup.object.contact_cell_id = CellId;
		Startup.object.contact_z = 1.0f;
		Startup.object.motion_state = Walking;
		Startup.object.playback_animation_id = WalkAnimation;
		Startup.object.playback_flags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
		Startup.object.playback_frame = 0.5;
		assert(AcPhysicsShadowSamples::ApplyStartup(Shadow, Startup));
		if (Case.bNewerMovement)
		{
			// Player startup made this cell resident. The new Ready command places the patroller.
			constexpr uint32_t InterpretedMotion = 0x003D0000u;
			constexpr uint32_t HasForwardCommand = 2u;
			constexpr uint32_t ReadyIndex = 3u;
			ObserveShadow(Shadow, {UpdateMotionMessageType, PatrollerId, 0x00020001u, 0,
				InterpretedMotion, HasForwardCommand, ReadyIndex});
			assert(Shadow.FindPose(PatrollerId));
		}
		Shadow.BeginRecordedTick(1.04);
		const std::optional<FPhysicsShadowPose> Initial = Shadow.FindPose(PatrollerId);
		assert(Initial);
		if (Case.TeleportStamp || Case.bNewerMovement)
		{
			assert(Initial->MotionState == Ready && Initial->Origin.Y == 10.0f);
		}
		else
		{
			assert(Initial->MotionState == Walking && Initial->Origin.Y == 11.0f &&
				Initial->AnimationId == WalkAnimation && Initial->AnimationFrame == 0.5 && Initial->bCyclic);
			Shadow.AdvanceRecordedObject(PatrollerId, 1.04, 1.0, false);
			const std::optional<FPhysicsShadowPose> Advanced = Shadow.FindPose(PatrollerId);
			assert(Advanced && Advanced->Origin.Y > 11.03f && Advanced->Origin.Y < 11.05f);
		}
	}
}

static void CheckNativeSmartBoxMovement(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
	uint32_t RunAnimation)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Fifteen = 0x41700000u;
	constexpr uint32_t Half = 0x3F000000u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t MoveToPosition = 0x003D0007u;
	constexpr uint32_t ChargeTowards = 0x210u;

	struct FCase
	{
		double ArrivalOffset = 0.0;
		bool bLateWake = false;
		bool bTurn = false;
	};
	for (const FCase Boundary : {FCase{-0.001}, FCase{0.0}, FCase{0.001}, FCase{-0.001, true}, FCase{0.0, false, true}})
	{
		FShadowState World;
		FPlayerMovement Player;
		assert(Player.Open(Folder));
		const auto Consume = [&World](const std::vector<uint8_t>& Bytes)
		{
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			return Message;
		};
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, {CreatePlayerMessageType, PlayerId});
		Consume(Bytes);
		Bytes.clear();
		AppendWords(Bytes, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Consume(Bytes);

		TNativeSmartBoxFrames<std::vector<uint8_t>> Frames;
		std::vector<uint16_t> Dispatched;
		const auto Pump = [&](double Now)
		{
			return Frames.Pump(Now, [&](bool bPending) { Player.Advance(World, Now, bPending); },
				[&](const std::vector<uint8_t>& Packet)
				{
					const FInboundMessage Message = Consume(Packet);
					Dispatched.push_back(std::get<FUpdateMotion>(Message.Payload).Update.MovementTimestamp);
					Player.Observe(World, Message, Now);
				});
		};
		assert(Pump(1.0));
		assert(Player.GetSnapshot().bGrounded);
		const double FirstDue = Frames.GetDeadline();
		if (Boundary.ArrivalOffset > 0.0)
		{
			assert(Pump(FirstDue));
		}
		for (const uint32_t Stamp : {1u, 2u})
		{
			std::vector<uint8_t> Packet;
			AppendWords(Packet, {UpdateMotionMessageType, PlayerId, (Stamp << 16) | 1u,
				0, MoveToPosition, CellId, Boundary.bTurn ? Fifteen : Ten, Boundary.bTurn ? Ten : Fifteen,
				0, ChargeTowards, Half, 0, Ten, Half, One, 0, 0x40000000u});
			Frames.Admit(std::move(Packet));
		}
		if (Boundary.ArrivalOffset != 0.0)
		{
			assert(!Pump(FirstDue + Boundary.ArrivalOffset));
		}
		assert(Dispatched.empty());
		assert(Player.GetSnapshot().Movement.Forward.Command == MotionCommand::Ready);
		const double DispatchTime = Boundary.bLateWake ? 1.22 : Frames.GetDeadline();
		assert(Pump(DispatchTime));
		assert((Dispatched == std::vector<uint16_t>{1, 2}));
		FPlayerMovementSnapshot First = Player.GetSnapshot();
		if (Boundary.bTurn)
		{
			assert(First.Movement.Turn.Command == MotionCommand::TurnRight && First.Position.Rotation.Z == 0.0f);
			for (int Step = 0; Step < 40 && First.Movement.Forward.Command != MotionCommand::RunForward; ++Step)
			{
				assert(First.Position.Origin.X == 10.0f && First.Position.Origin.Y == 10.0f);
				assert(Pump(Frames.GetDeadline()));
				First = Player.GetSnapshot();
			}
		}
		assert(First.Movement.Forward.Command == MotionCommand::RunForward);
		assert(First.Cursor && First.Cursor->Clip.AnimationId == RunAnimation && First.Cursor->Frame == 0.0);
		assert(First.Position.Origin.X == 10.0f && First.Position.Origin.Y == 10.0f);
		assert(!Pump(Frames.GetDeadline() - 0.001));
		assert(Pump(Frames.GetDeadline()));
		const FPlayerMovementSnapshot Next = Player.GetSnapshot();
		assert(Next.Cursor && std::abs(Next.Cursor->Frame - 1.0) < 0.001);
		const float Position = Boundary.bTurn ? Next.Position.Origin.X : Next.Position.Origin.Y;
		assert(std::abs(Position - (10.0f + 1.0f / 30.0f)) < 0.001f);
	}
}

static void CheckRemoteMoveToDispatch(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
	uint32_t TurnAnimation, uint32_t StyleLinkAnimation, uint32_t ActionAnimation)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t PatrollerId = 0x80000001u;
	constexpr uint32_t LinkedActorId = 0x80000002u;
	constexpr uint32_t ActionActorId = 0x80000003u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Eight = 0x41000000u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Twelve = 0x41400000u;
	constexpr uint32_t Sixteen = 0x41800000u;
	constexpr uint32_t Eighteen = 0x41900000u;
	constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
	constexpr uint32_t IdleMoveTo = 0x003D0007u;
	constexpr uint32_t CombatMoveTo = 0x003E0007u;
	constexpr uint32_t IdleTurnToObject = 0x003D0008u;
	constexpr uint32_t CombatTurnToObject = 0x003E0008u;
	constexpr uint32_t StopBeforeTurn = 0x10000u;
	constexpr uint32_t MayWalkTowards = 0x201u;
	constexpr uint32_t TurnRightIndex = 0x0Du;
	FPhysicsShadow Shadow;
	assert(Shadow.Open(Folder));
	ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
	ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
		0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	ObserveShadow(Shadow, {CreateObjectMessageType, PatrollerId, 0x11, PositionAndSetup,
		0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	ObserveShadow(Shadow, {CreateObjectMessageType, LinkedActorId, 0x11, PositionAndSetup,
		0x400, CellId, Sixteen, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	ObserveShadow(Shadow, {CreateObjectMessageType, ActionActorId, 0x11, PositionAndSetup,
		0x400, CellId, Sixteen, Sixteen, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
	Shadow.BeginRecordedTick(1.0);
	const auto MoveTo = [&](uint32_t Actor, uint32_t Stamp, uint32_t Command, uint32_t TargetX, double Time)
	{
		ObserveShadow(Shadow, {UpdateMotionMessageType, Actor, (Stamp << 16) | 1u, Stamp, Command, CellId, TargetX, Eighteen,
			0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One}, Time);
	};
	MoveTo(PatrollerId, 1, IdleMoveTo, Eight, 1.0);
	const std::optional<FPhysicsShadowPose> Turn = Shadow.FindPose(PatrollerId);
	assert(Turn && Turn->AuxiliaryMotion == TurnRightIndex && Turn->AnimationId == TurnAnimation &&
		Turn->bCyclic && Turn->AnimationFrame > 18.9);
	Shadow.AdvanceRecordedObject(PatrollerId, 1.04, 1.0, false);
	const std::optional<FPhysicsShadowPose> Advanced = Shadow.FindPose(PatrollerId);
	assert(Advanced && Advanced->AnimationFrame < Turn->AnimationFrame);
	MoveTo(PatrollerId, 2, IdleMoveTo, Sixteen, 1.045);
	MoveTo(PatrollerId, 3, IdleMoveTo, Eight, 1.045);
	const std::optional<FPhysicsShadowPose> Restarted = Shadow.FindPose(PatrollerId);
	assert(Restarted && Restarted->AuxiliaryMotion == TurnRightIndex && Restarted->AnimationId == TurnAnimation &&
		Restarted->AnimationFrame == Turn->AnimationFrame && Restarted->Origin.X == Advanced->Origin.X &&
		Restarted->Origin.Y == Advanced->Origin.Y);

	MoveTo(LinkedActorId, 1, CombatMoveTo, Twelve, 1.045);
	const std::optional<FPhysicsShadowPose> Linked = Shadow.FindPose(LinkedActorId);
	assert(Linked && Linked->AuxiliaryMotion == 0 && Linked->AnimationId == StyleLinkAnimation && !Linked->bCyclic);

	ObserveShadow(Shadow, {UpdateMotionMessageType, PatrollerId, 0x00040001u, 4, IdleTurnToObject,
		LinkedActorId, 0, StopBeforeTurn, One, 0}, 1.045);
	const std::optional<FPhysicsShadowPose> ResolvedTurn = Shadow.FindPose(PatrollerId);
	assert(ResolvedTurn && ResolvedTurn->AuxiliaryMotion == TurnRightIndex &&
		ResolvedTurn->AnimationId == TurnAnimation && ResolvedTurn->AnimationFrame == 0.0);

	ObserveShadow(Shadow, {UpdateMotionMessageType, LinkedActorId, 0x00020001u, 2, CombatTurnToObject,
		PatrollerId, 0, StopBeforeTurn, One, 0}, 1.045);
	const std::optional<FPhysicsShadowPose> BlockedTurn = Shadow.FindPose(LinkedActorId);
	assert(BlockedTurn && !BlockedTurn->AuxiliaryMotion && BlockedTurn->AnimationId == StyleLinkAnimation &&
		!BlockedTurn->bCyclic);

	constexpr uint32_t CombatInterpreted = 0x003E0000u;
	ObserveShadow(Shadow, {UpdateMotionMessageType, ActionActorId, 0x00010001u, 1, CombatInterpreted, 1, 0x003E}, 1.045);
	Shadow.AdvanceRecordedObject(ActionActorId, 1.10, 1.045, false);
	// The duplicate movement stamp must not queue a third link.
	for (uint32_t Stamp : {2u, 3u, 3u})
	{
		ObserveShadow(Shadow, {UpdateMotionMessageType, ActionActorId, (Stamp << 16) | 1u, Stamp, CombatInterpreted,
			0x07, 0x005F003Eu, One}, 1.10);
	}
	Shadow.AdvanceRecordedObject(ActionActorId, 1.15, 1.10, false);
	const std::optional<FPhysicsShadowPose> Repeated = Shadow.FindPose(ActionActorId);
	assert(Repeated && !Repeated->bCyclic && Repeated->AnimationId == ActionAnimation &&
		std::abs(Repeated->AnimationFrame - 0.5) < 0.0001);
	Shadow.AdvanceRecordedObject(ActionActorId, 1.18, 1.15, false);
	const std::optional<FPhysicsShadowPose> Completed = Shadow.FindPose(ActionActorId);
	assert(Completed && Completed->bCyclic);

	// Changing style and carrying the same action must queue just one link.
	ObserveShadow(Shadow, {UpdateMotionMessageType, ActionActorId, 0x00040001u, 4, 0x003D0000u,
		0x07, 0x005F003Du, One}, 1.18);
	const std::optional<FPhysicsShadowPose> Reapplied = Shadow.FindPose(ActionActorId);
	assert(Reapplied && !Reapplied->bCyclic && Reapplied->AnimationId == ActionAnimation);
	Shadow.AdvanceRecordedObject(ActionActorId, 1.23, 1.18, false);
	const std::optional<FPhysicsShadowPose> AfterStyleChange = Shadow.FindPose(ActionActorId);
	assert(AfterStyleChange && AfterStyleChange->bCyclic);
}

static void CheckNativeRemoteMoveToPublication(const std::filesystem::path& Folder, uint32_t SetupId,
	uint32_t CellId, uint32_t TurnAnimation, uint32_t StyleLinkAnimation)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t PatrollerId = 0x80000001u;
	constexpr uint32_t LinkedActorId = 0x80000002u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Eight = 0x41000000u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Twelve = 0x41400000u;
	constexpr uint32_t Sixteen = 0x41800000u;
	constexpr uint32_t Eighteen = 0x41900000u;
	constexpr uint32_t IdleMoveTo = 0x003D0007u;
	constexpr uint32_t CombatMoveTo = 0x003E0007u;
	constexpr uint32_t MayWalkTowards = 0x201u;

	FShadowState World;
	FPlayerMovement Player;
	FRemoteMovement Remotes;
	assert(Player.Open(Folder));
	const auto Consume = [&](const std::vector<uint8_t>& Bytes, double Time = 1.0)
	{
		FInboundMessage Message;
		assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		Player.Observe(World, Message, Time);
		return Message;
	};
	std::vector<uint8_t> Identity;
	AppendWords(Identity, {CreatePlayerMessageType, PlayerId});
	Consume(Identity);
	const auto Create = [&](uint32_t Id, uint32_t X)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, {CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, X, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Consume(Bytes);
	};
	Create(PlayerId, Ten);
	Create(PatrollerId, Twelve);
	Create(LinkedActorId, Sixteen);
	assert(Remotes.Open(Folder, Player, World, 1.0));
	for (const uint32_t Id : {PatrollerId, LinkedActorId})
	{
		std::vector<uint8_t> Ready;
		AppendWords(Ready, {UpdateMotionMessageType, Id, 0x00010001u, 0, 0x003D0000u, 2, 3});
		Remotes.Observe(World, Consume(Ready), 1.0, false);
	}

	TNativeSmartBoxFrames<std::vector<uint8_t>> Frames;
	std::vector<FRemoteMovementSnapshot> Snapshots;
	const auto Sample = [&](uint32_t Id) -> FRemoteMovementSnapshot
	{
		const auto Row = std::find_if(Snapshots.begin(), Snapshots.end(),
			[Id](const FRemoteMovementSnapshot& Entry) { return Entry.ObjectId == Id; });
		assert(Row != Snapshots.end());
		return *Row;
	};
	FRemoteMovementSnapshot BeforeDispatch{};
	const auto Pump = [&](double Time)
	{
		assert(Frames.Pump(Time,
			[&](bool bPending)
			{
				Player.Advance(World, Time, bPending);
				Remotes.Advance(World, Time);
				Remotes.CollectSnapshots(Snapshots);
				BeforeDispatch = Sample(PatrollerId);
			},
			[&](const std::vector<uint8_t>& Bytes)
			{
				const FInboundMessage Message = Consume(Bytes, Time);
				Remotes.Observe(World, Message, Time, true);
			}));
		Remotes.CollectSnapshots(Snapshots);
	};
	const auto AdmitMove = [&](uint32_t Id, uint32_t Stamp, uint32_t Command, uint32_t TargetX)
	{
		std::vector<uint8_t> Packet;
		AppendWords(Packet, {UpdateMotionMessageType, Id, (Stamp << 16) | 1u, Stamp, Command, CellId, TargetX,
			Eighteen, 0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One});
		Frames.Admit(std::move(Packet));
	};
	Pump(1.0);
	AdmitMove(PatrollerId, 2, IdleMoveTo, Eight);
	Pump(Frames.GetDeadline());
	const FRemoteMovementSnapshot Turn = Sample(PatrollerId);
	assert(Turn.Movement && Turn.Movement->Turn.Command == MotionCommand::TurnRight);
	assert(Turn.Cursor && Turn.Cursor->Clip.AnimationId == TurnAnimation &&
		Turn.Cursor->Clip.FrameRate < 0.0f && Turn.Cursor->bCyclic && Turn.Cursor->Frame > 18.9);
	Pump(Frames.GetDeadline());
	const FRemoteMovementSnapshot Advanced = Sample(PatrollerId);
	assert(Advanced.Cursor && Advanced.Cursor->Frame < Turn.Cursor->Frame);
	assert(Advanced.PlaybackGeneration == Turn.PlaybackGeneration);

	AdmitMove(PatrollerId, 3, IdleMoveTo, Sixteen);
	AdmitMove(PatrollerId, 4, IdleMoveTo, Eight);
	AdmitMove(PatrollerId, 5, IdleMoveTo, Sixteen);
	AdmitMove(PatrollerId, 6, IdleMoveTo, Eight);
	AdmitMove(LinkedActorId, 2, CombatMoveTo, Twelve);
	Pump(Frames.GetDeadline());
	const FRemoteMovementSnapshot Restarted = Sample(PatrollerId);
	assert(Restarted.Instance == 1 && Restarted.Movement && Restarted.Movement->Turn.Command == MotionCommand::TurnRight);
	assert(Restarted.Cursor && Restarted.Cursor->Clip.AnimationId == TurnAnimation &&
		Restarted.Cursor->Frame == Turn.Cursor->Frame && Restarted.PlaybackGeneration != Advanced.PlaybackGeneration);
	assert(Restarted.Position.Origin.X == BeforeDispatch.Position.Origin.X &&
		Restarted.Position.Origin.Y == BeforeDispatch.Position.Origin.Y &&
		Restarted.Position.Origin.Z == BeforeDispatch.Position.Origin.Z);
	const FRemoteMovementSnapshot Linked = Sample(LinkedActorId);
	assert(Linked.Movement && !Linked.Movement->Turn.Command && Linked.Cursor &&
		Linked.Cursor->Clip.AnimationId == StyleLinkAnimation && !Linked.Cursor->bCyclic);
	Pump(Frames.GetDeadline());
	const FRemoteMovementSnapshot Next = Sample(PatrollerId);
	assert(Next.Cursor && Next.Cursor->Frame < Restarted.Cursor->Frame &&
		Next.PlaybackGeneration == Restarted.PlaybackGeneration);
	// The one-frame 30 fps style link completes on the next physics pass.
	const FRemoteMovementSnapshot CompletedLink = Sample(LinkedActorId);
	assert(CompletedLink.Cursor && CompletedLink.Cursor->Clip.AnimationId != StyleLinkAnimation &&
		CompletedLink.PlaybackGeneration != Linked.PlaybackGeneration);

	Remotes.Reset();
	Remotes.CollectSnapshots(Snapshots);
	assert(Snapshots.empty());
}

// #7309: ACE re-sends a run MoveTo to a monster the pack blocks while its server position never moves. With the
// stall hold (the Modern server-path switch) the client stands it in Ready instead of running it in place, and
// resumes the MoveTo once the server position moves; without it the client keeps running, as retail does.
static void CheckServerStallHold(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId, bool bHold)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t BlockedId = 0x80000001u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Twelve = 0x41400000u;
	constexpr uint32_t Twenty = 0x41A00000u;
	constexpr uint32_t Thirty = 0x41F00000u;
	constexpr uint32_t IdleMoveTo = 0x003D0007u;
	constexpr uint32_t MayWalkTowards = 0x201u;

	FShadowState World;
	FPlayerMovement Player;
	FRemoteMovement Remotes;
	assert(Player.Open(Folder));
	const auto Deliver = [&](std::initializer_list<uint32_t> Words, double Time)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, Words);
		FInboundMessage Message{};
		assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
		Player.Observe(World, Message, Time);
		Remotes.Observe(World, Message, Time, true);
	};
	const auto Create = [&](uint32_t Id, uint32_t X)
	{
		Deliver({CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, X, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
	};
	Deliver({CreatePlayerMessageType, PlayerId}, 1.0);
	Create(PlayerId, Ten);
	Create(BlockedId, Twelve);
	assert(Remotes.Open(Folder, Player, World, 1.0));
	Remotes.SetServerStallHold(bHold);
	std::vector<FRemoteMovementSnapshot> Snapshots;
	const auto Movement = [&]() -> FMotionMovement
	{
		Remotes.CollectSnapshots(Snapshots);
		const auto Row = std::find_if(Snapshots.begin(), Snapshots.end(),
			[BlockedId](const FRemoteMovementSnapshot& Entry) { return Entry.ObjectId == BlockedId; });
		assert(Row != Snapshots.end() && Row->Movement);
		return *Row->Movement;
	};
	const auto IsMoving = [](const FMotionMovement& Moving)
	{
		return Moving.Forward.Command != MotionCommand::Ready || Moving.Turn.Command != 0;
	};
	Deliver({UpdateMotionMessageType, BlockedId, 0x00010001u, 0, 0x003D0000u, 2, 3}, 1.0);
	Player.Advance(World, 1.0);
	Remotes.Advance(World, 1.0);
	// A run MoveTo toward a point 20 m off, which the server never lets it reach.
	Deliver({UpdateMotionMessageType, BlockedId, 0x00020001u, 2, IdleMoveTo, CellId, Thirty, Thirty, 0, MayWalkTowards,
		One, 0, Ten, One, Ten, 0, One}, 1.0);
	Player.Advance(World, 1.0);
	Remotes.Advance(World, 1.0);
	assert(IsMoving(Movement()));
	// The server's position stays at the creature's spot, a position every 0.2 s.
	double Time = 1.0;
	for (uint32_t Stamp = 1; Stamp <= 4; ++Stamp)
	{
		Time += 0.2;
		Deliver({UpdatePositionMessageType, BlockedId, 0x70, CellId, Twelve, Ten, 0, One, (Stamp << 16) | 1u, 0}, Time);
		Player.Advance(World, Time);
		Remotes.Advance(World, Time);
	}
	assert(IsMoving(Movement()) == !bHold);
	if (!bHold)
	{
		return;
	}
	// The server moves it again: the held MoveTo resumes.
	Time += 0.2;
	Deliver({UpdatePositionMessageType, BlockedId, 0x70, CellId, Twenty, Ten, 0, One, (5u << 16) | 1u, 0}, Time);
	Player.Advance(World, Time);
	Remotes.Advance(World, Time);
	assert(IsMoving(Movement()));
}

static void CheckRemoteGroundMotion(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
	uint32_t RunAnimation, uint32_t FallAnimation)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t RunnerId = 0x80000001u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Twelve = 0x41400000u;
	constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
	constexpr uint32_t RunState = 0x003D0007u;
	FPhysicsShadow Shadow;
	assert(Shadow.Open(Folder));
	ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId}, 1.0);
	ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
		0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
	ObserveShadow(Shadow, {CreateObjectMessageType, RunnerId, 0x11, PositionAndSetup,
		0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
	Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
	Shadow.BeginRecordedTick(1.0);
	ObserveShadow(Shadow, {UpdateMotionMessageType, RunnerId, 0x00010001u, 1, 0x003D0000u,
		0x07, 0x0007003Du, One}, 1.0);
	const std::optional<FPhysicsShadowPose> Ground = Shadow.FindPose(RunnerId);
	assert(Ground && Ground->bWalkable && Ground->MotionState == RunState && Ground->AnimationId == RunAnimation);

	// An upward impulse creates a genuine support loss on a flat synthetic block.
	ObserveShadow(Shadow, {VectorUpdateMessageType, RunnerId, 0, 0, 0x40A00000u, 0, 0, 0, 0x00010001u}, 1.0);
	Shadow.AdvanceRecordedObject(RunnerId, 1.06, 1.0, false);
	const std::optional<FPhysicsShadowPose> Edge = Shadow.FindPose(RunnerId);
	assert(Edge && !Edge->bWalkable && !Edge->Contact && Edge->MotionState == RunState &&
		Edge->AnimationId == FallAnimation && Edge->AnimationFrame == 0.0);
	Shadow.AdvanceRecordedObject(RunnerId, 1.12, 1.06, false);
	const std::optional<FPhysicsShadowPose> Flight = Shadow.FindPose(RunnerId);
	assert(Flight && !Flight->bWalkable && Flight->MotionState == RunState && Flight->AnimationId == FallAnimation);
	assert(std::abs(Flight->Origin.Y - (Edge->Origin.Y + 0.24f)) < 0.0001f && Flight->Origin.Z < Edge->Origin.Z);

	std::optional<FPhysicsShadowPose> Landed;
	for (int Step = 3; Step <= 10; ++Step)
	{
		Shadow.AdvanceRecordedObject(RunnerId, 1.0 + 0.06 * Step, 1.0 + 0.06 * (Step - 1), false);
		Landed = Shadow.FindPose(RunnerId);
		if (Landed && Landed->bWalkable)
		{
			break;
		}
	}
	assert(Landed && Landed->bWalkable && Landed->Contact && Landed->MotionState == RunState &&
		Landed->AnimationId == RunAnimation && Landed->AnimationFrame == 0.0);

	// A teleport to a point above the floor must not synthesize a running launch.
	ObserveShadow(Shadow, {UpdatePositionMessageType, RunnerId, 0x70u, CellId, Twelve, Ten, 0x40000000u,
		One, 0x00010001u, 1}, 1.65);
	const std::optional<FPhysicsShadowPose> Teleported = Shadow.FindPose(RunnerId);
	assert(Teleported && !Teleported->Contact && !Teleported->bWalkable && Teleported->Origin.Z == 2.0f &&
		Teleported->AnimationId == RunAnimation);
}

static void CheckRemoteStartupStyle(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
	uint32_t WakeLinkAnimation, uint32_t StyleLinkAnimation, uint32_t ReadyAnimation)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t ActorId = 0x80000001u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Ten = 0x41200000u;
	constexpr uint32_t Twelve = 0x41400000u;
	constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
	constexpr uint32_t CombatReady = 0x003E0003u;
	std::optional<FPhysicsShadowPose> ResidentTransition;
	for (bool bResumeStartup : {false, true})
	{
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, ActorId, 0x11, PositionAndSetup,
			0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		if (!bResumeStartup)
		{
			Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
			Shadow.BeginRecordedTick(1.0);
		}
		ObserveShadow(Shadow, {UpdateMotionMessageType, ActorId, 0x00010001u, 1, 0x003D0000u, 3, 0x0014003Du});
		ObserveShadow(Shadow, {UpdateMotionMessageType, ActorId, 0x00020001u, 2, 0x003E0000u, 3, 0x0003003Eu});
		if (bResumeStartup)
		{
			assert(!Shadow.FindPose(ActorId));
			const FMotionCursor Cursor{{WakeLinkAnimation, 0, 0, -30.0f}, 0.75, false};
			Shadow.SeedStartupAnimation(ActorId, 1.0, Cursor, CombatReady, 0, ResidentTransition);
			Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
			Shadow.BeginRecordedTick(1.0);
		}
		const std::optional<FPhysicsShadowPose> Wake = Shadow.FindPose(ActorId);
		assert(Wake && Wake->MotionState == CombatReady && Wake->AnimationId == WakeLinkAnimation && !Wake->bCyclic);
		if (bResumeStartup)
		{
			assert(Wake->AnimationFrame == 0.75);
		}
		else
		{
			ResidentTransition = Wake;
		}
		Shadow.AdvanceRecordedObject(ActorId, 1.04, 1.0, false);
		const std::optional<FPhysicsShadowPose> ChangeStyle = Shadow.FindPose(ActorId);
		assert(ChangeStyle && ChangeStyle->AnimationId == StyleLinkAnimation && !ChangeStyle->bCyclic);
		Shadow.AdvanceRecordedObject(ActorId, 1.08, 1.04, false);
		const std::optional<FPhysicsShadowPose> Ready = Shadow.FindPose(ActorId);
		assert(Ready && Ready->AnimationId == ReadyAnimation && Ready->bCyclic);
	}
}

static void CheckMovementAfterTeleport(const std::filesystem::path& Folder)
{
	using namespace AcCore;
	constexpr uint32_t SetupId = 0x02000001u;
	constexpr uint32_t PropSetupId = 0x02000002u;
	constexpr uint32_t AnimationId = 0x03000001u;
	constexpr uint32_t CombatReadyAnimation = 0x03000002u;
	constexpr uint32_t StyleLinkAnimation = 0x03000003u;
	constexpr uint32_t TurnAnimation = 0x03000005u;
	constexpr uint32_t FallAnimation = 0x03000006u;
	constexpr uint32_t WakeLinkAnimation = 0x03000007u;
	constexpr uint32_t SleepingAnimation = 0x03000008u;
	constexpr uint32_t CombatRunAnimation = 0x03000009u;
	constexpr uint32_t MotionTableId = 0x09000001u;
	constexpr uint32_t LaunchScript = 0x33000001u;
	constexpr uint32_t DelayedScript = 0x33000002u;
	constexpr uint32_t ScriptTable = 0x34000001u;
	constexpr uint32_t BlockId = 0x1234FFFFu;
	constexpr uint32_t BlockInfoId = 0x1234FFFEu;
	constexpr uint32_t StartCell = 0x12340001u;
	constexpr uint32_t EndCell = 0x12340002u;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t ObstacleId = 0x50000002u;
	constexpr uint32_t IdleStyle = 0x8000003Du;
	constexpr uint32_t CombatStyle = 0x8000003Eu;
	constexpr uint32_t CompletedAction = 0x1000005Fu;
	constexpr uint32_t Quarter = 0x3E800000u;
	constexpr uint32_t Half = 0x3F000000u;
	constexpr uint32_t One = 0x3F800000u;
	constexpr uint32_t Ten = 0x41200000u;
	std::map<uint32_t, std::vector<uint8_t>> Portal{
		{SetupId, {}}, {PropSetupId, MakeCylinderSetup(PropSetupId)}, {AnimationId, MakeUnposedAnimation(AnimationId)},
		{MotionTableId, {}}, {0x0E000003u, {}},
		{0x0E000004u, {}}, {0x0E000018u, {}}, {0x13000000u, {}},
		{LaunchScript, {}}, {DelayedScript, {}}, {ScriptTable, {}},
		{CombatReadyAnimation, MakeUnposedAnimation(CombatReadyAnimation)},
		{StyleLinkAnimation, MakeUnposedAnimation(StyleLinkAnimation)},
		{TurnAnimation, MakeUnposedAnimation(TurnAnimation, 20)}, {FallAnimation, MakeUnposedAnimation(FallAnimation, 20)},
		{WakeLinkAnimation, MakeUnposedAnimation(WakeLinkAnimation)}, {SleepingAnimation, MakeUnposedAnimation(SleepingAnimation)},
		{CombatRunAnimation, MakeUnposedAnimation(CombatRunAnimation, 20)}
	};
	AppendWords(Portal[SetupId], {SetupId, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter,
		One, Quarter, Half, Half});
	Portal[SetupId].resize(Portal[SetupId].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[SetupId], {0, AnimationId, 0, MotionTableId, 0, 0});
	AppendWords(Portal[MotionTableId], {MotionTableId, IdleStyle, 2, IdleStyle, MotionCommand::Ready,
		CombatStyle, MotionCommand::Ready, 10,
		0x003D0003u, 1, AnimationId, 0, 0, 0x41F00000u,
		0x003D0005u, 0x00010001u, AnimationId, 0, 0, 0x41F00000u, 0, One, 0,
		0x003D0007u, 1, AnimationId, 0, 0, 0x41F00000u,
		0x003D000Du, 1, TurnAnimation, 0, 19, 0x41F00000u,
		0x003D0015u, 1, FallAnimation, 0, 19, 0x41F00000u,
		0x003D0014u, 1, SleepingAnimation, 0, 0, 0x41F00000u,
		0x003E0003u, 1, CombatReadyAnimation, 0, 0, 0x41F00000u,
		0x003E0007u, 0x00010001u, CombatRunAnimation, 0, 19, 0x41F00000u, 0, One, 0,
		0x003E000Du, 0x00020001u, TurnAnimation, 0, 19, 0x41F00000u, 0, 0, One,
		0x003E0014u, 1, SleepingAnimation, 0, 0, 0x41F00000u,
		0, 5, 0x003D0003u, 2, CombatStyle, 1, StyleLinkAnimation, 0, 0, 0xC1F00000u,
		CompletedAction, 1, AnimationId, 0, 0, 0x41F00000u,
		0x003E0003u, 2, CompletedAction, 1, AnimationId, 0, 0, 0x41F00000u,
		MotionCommand::RunForward, 1, StyleLinkAnimation, 0, 0, 0x41F00000u,
		0x003E0007u, 1, MotionCommand::Ready, 1, StyleLinkAnimation, 0, 0, 0x41F00000u,
		0x003D0014u, 1, MotionCommand::Ready, 1, WakeLinkAnimation, 0, 0, 0xC1F00000u,
		0x003E0014u, 1, MotionCommand::Ready, 1, WakeLinkAnimation, 0, 0, 0xC1F00000u});
	AppendWords(Portal[0x0E000003u], {0x0E000003u});
	Portal[0x0E000003u].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004u], {0x0E000004u, 0});
	AppendWords(Portal[0x0E000018u], {0x0E000018u});
	Portal[0x0E000018u].resize(4 + 12 * 4);
	AppendWords(Portal[0x13000000u], {0x13000000u, 1, 3, 0});
	Portal[0x13000000u].resize(16 + 32 + 256 * 4);
	AppendWords(Portal[ScriptTable], {ScriptTable, 1, 4, 2, 0, LaunchScript, One, 0});
	AppendWords(Portal[LaunchScript], {LaunchScript, 2, 0, 0, static_cast<uint32_t>(EAnimationHookType::Scale), 0,
		0x40000000u, 0, 0, 0x3FD00000u, static_cast<uint32_t>(EAnimationHookType::Sound), 0, 0});
	AppendWords(Portal[DelayedScript], {DelayedScript, 1, 0, 0x3FD80000u,
		static_cast<uint32_t>(EAnimationHookType::Scale), 0, 0x40000000u, 0});
	std::map<uint32_t, std::vector<uint8_t>> Cells{{BlockId, {}}, {BlockInfoId, {}}};
	AppendWords(Cells[BlockId], {BlockId, 1});
	Cells[BlockId].resize(252);
	constexpr uint32_t RestrictedCell = 0x12340003u;
	constexpr uint32_t HouseMarker = 0x79123401u;
	AppendWords(Cells[BlockInfoId], {BlockInfoId, 0, 1, PropSetupId, Ten, 0x42000000u, 0, One, 0, 0, 0,
		0x10000u, 0x01000001u, RestrictedCell, HouseMarker});
	constexpr uint32_t RemoteDestinationBlock = 0x1236FFFFu;
	Cells.emplace(RemoteDestinationBlock, Cells.at(BlockId));
	PutWord(Cells.at(RemoteDestinationBlock), 0, RemoteDestinationBlock);

	const std::filesystem::path PortalPath = Folder / "client_portal.dat";
	const std::filesystem::path CellPath = Folder / "client_cell_1.dat";
	WriteMovementDat(PortalPath, Portal);
	WriteMovementDat(CellPath, Cells);
	AcCoreTest::CheckPlayerHouseEntry(Folder, SetupId, EndCell, RestrictedCell, HouseMarker);
	AcCoreTest::CheckInterpretedCombat(Folder, SetupId, StartCell, AnimationId, true);
	AcCoreTest::CheckInterpretedCombat(Folder, SetupId, StartCell, AnimationId, false);
	AcCoreTest::CheckLethalSwingFromApproach(Folder, SetupId, StartCell, CombatReadyAnimation, CombatRunAnimation, AnimationId);
	CheckResidentPatrolStartup(Folder, SetupId, StartCell, AnimationId);
	CheckRemoteStartupStyle(Folder, SetupId, StartCell, WakeLinkAnimation, StyleLinkAnimation, CombatReadyAnimation);
	CheckRemoteMoveToDispatch(Folder, SetupId, StartCell, TurnAnimation, StyleLinkAnimation, AnimationId);
	CheckNativeRemoteMoveToPublication(Folder, SetupId, StartCell, TurnAnimation, StyleLinkAnimation);
	CheckServerStallHold(Folder, SetupId, StartCell, false);
	CheckServerStallHold(Folder, SetupId, StartCell, true);
	CheckRemoteGroundMotion(Folder, SetupId, StartCell, AnimationId, FallAnimation);
	{
		constexpr uint32_t MissileId = 0x80000001u;
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		ObserveShadow(Shadow, {CreateObjectMessageType, MissileId, 0x11,
			PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup |
			PhysicsDescFlags::HasPhysicsScriptTable | PhysicsDescFlags::HasVelocity,
			ObjectPhysics::Missile | 0x20000u, StartCell, 0x41080000u, Ten, 0x3D4CCCCDu, One, 0, 0, 0,
			ScriptTable, SetupId, Ten, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {PlayScriptTypeMessageType, MissileId, 4, 0});
		Shadow.BeginRecordedTick(1.05);
		Shadow.AdvanceRecordedObject(MissileId, 1.05, 1.0, false);
		const std::optional<FPhysicsShadowPose> First = Shadow.FindPose(MissileId);
		assert(First && std::abs(First->Origin.X - 9.0f) < 0.001f);
		Shadow.AdvanceRecordedObject(MissileId, 1.085, 1.05, false);
		const std::optional<FPhysicsShadowPose> Impact = Shadow.FindPose(MissileId);
		assert(Impact && std::abs(Impact->Origin.X - First->Origin.X) < 0.001f);

		// First sweep ends at 2.2, but the script scheduler already sees 2.46.
		constexpr uint32_t DelayedMissileId = MissileId + 1;
		ObserveShadow(Shadow, {CreateObjectMessageType, DelayedMissileId, 0x11,
			PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup | PhysicsDescFlags::HasVelocity,
			ObjectPhysics::Missile | 0x20000u, StartCell, 0x410A0000u, Ten, 0x3D4CCCCDu, One, 0, 0, 0,
			SetupId, 0x40000000u, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 2.0);
		ObserveShadow(Shadow, {PlayScriptIdMessageType, DelayedMissileId, DelayedScript}, 2.0);
		Shadow.BeginRecordedTick(2.46);
		Shadow.AdvanceRecordedObject(DelayedMissileId, 2.46, 2.0, false);
		const std::optional<FPhysicsShadowPose> CatchUpImpact = Shadow.FindPose(DelayedMissileId);
		assert(CatchUpImpact && std::abs(CatchUpImpact->Origin.X - 9.025f) < 0.001f);
	}
	constexpr uint32_t PlayerDescription = 0x8u;
	for (uint32_t OtherDescription : {0u, PlayerDescription})
	{
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		constexpr uint32_t Eleven = 0x41300000u;
		constexpr uint32_t OtherId = 0x50000002u;
		constexpr uint32_t GroundPhysics = 0x400u;
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			GroundPhysics, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, PlayerDescription});
		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		ObserveShadow(Shadow, {CreateObjectMessageType, OtherId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			GroundPhysics, StartCell, Ten, Eleven, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, OtherDescription});
		const bool bWalking = OtherDescription == 0;
		if (bWalking)
		{
			ObserveShadow(Shadow, {UpdateMotionMessageType, OtherId, 0x00010001u, 0, 0x003D0000u, 2, 5});
		}
		assert(Shadow.ApplyDrive({PlayerId, FPhysicsShadowDrive::EKind::Motion, MotionCommand::WalkForward, true}, 1.0));
		for (int Step = 1; Step <= 15; ++Step)
		{
			const double Now = 1.0 + Step * 0.1;
			Shadow.BeginRecordedTick(Now);
			Shadow.AdvanceRecordedObject(OtherId, Now, Now - 0.1, false);
			Shadow.AdvanceRecordedObject(PlayerId, Now, Now - 0.1, false);
		}
		const std::optional<FPhysicsShadowPose> Other = Shadow.FindPose(OtherId);
		const std::optional<FPhysicsShadowPose> Player = Shadow.FindPose(PlayerId);
		assert(Other && (bWalking ? Other->Origin.Y > 12.0f : Other->Origin.Y == 11.0f));
		// The walker moved off its wire position, and the ordinary player allows overlap.
		assert(Player && Player->Origin.Y > 11.0f);
	}
	for (const bool bActivated : {false, true})
	{
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, ObstacleId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, StartCell, Ten, 0x41300000u, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {UpdateMotionMessageType, ObstacleId, 0x00010001u, 0, 0x003E0000u, 1, 0x3E});
		FPhysicsShadowPose AtStartup{};
		AtStartup.CellId = StartCell;
		AtStartup.Origin = {10.0f, 12.0f, 0.005f};
		AtStartup.Contact = FDatPlane{{0, 0, 1}, 0};
		AtStartup.ContactCellId = StartCell;
		AtStartup.bWalkable = true;
		AtStartup.MotionState = 0x003E0003u;
		const FMotionCursor Link{{StyleLinkAnimation, 0, 0, -30.0f}, 0.75, false};
		if (bActivated)
		{
			Shadow.ObserveActivation(ObstacleId, 1.0, {});
		}
		Shadow.SeedStartupAnimation(ObstacleId, 1.0, Link, AtStartup.MotionState, 0, AtStartup);
		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		Shadow.BeginRecordedTick(1.01);
		Shadow.AdvanceRecordedObject(ObstacleId, 1.01, 1.0, false);
		const std::optional<FPhysicsShadowPose> Advanced = Shadow.FindPose(ObstacleId);
		assert(Advanced);
		if (bActivated)
		{
			assert(Advanced->bCyclic && Advanced->AnimationId == CombatReadyAnimation);
			assert(Advanced->Origin.Y == 11.0f);
		}
		else
		{
			assert(!Advanced->bCyclic && Advanced->AnimationId == StyleLinkAnimation);
			assert(Advanced->Origin.Y == 12.0f && std::abs(Advanced->AnimationFrame - 0.45) < 0.001);
		}
	}
	{
		FShadowState World;
		const auto Consume = [&World](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			return Message;
		};
		Consume({CreatePlayerMessageType, PlayerId});
		Consume({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		{
			FPlayerMovement Playback;
			assert(Playback.Open(Folder, true));
			const FMotionCursor Initial{{AnimationId, 0, 0, 30.0f}, 0.5, true};
			Playback.SeedStartupAnimation(World, 1.0, Initial);
			assert(Playback.GetSnapshot().Cursor && Playback.GetSnapshot().Cursor->Frame == 0.5);
			Playback.AdvanceRecorded(World, 1.04, 1.0, {});
			const std::optional<FMotionCursor> Advanced = Playback.GetSnapshot().Cursor;
			assert(Advanced && Advanced->Frame > 0.699 && Advanced->Frame < 0.701);
		}
		{
			FPlayerMovement Playback;
			assert(Playback.Open(Folder, true));
			Playback.Advance(World, 0.9);
			FPlayerMovementInput Input{1, 0, 0, false, false, true, {}};
			Playback.ApplyRecordedInput(Input, 0.91, false, false);
			Input.Forward = 0;
			Playback.ApplyRecordedInput(Input, 0.92, false, false);
			const FMotionCursor Initial{{CombatReadyAnimation, 0, 0, 30.0f}, 0.5, true};
			Playback.SeedStartupAnimation(World, 1.0, Initial, 0x003E005Fu);
			Input.bRun = true;
			Playback.ApplyRecordedInput(Input, 1.01, false, true);
			Playback.AdvanceRecorded(World, 1.04, 1.0, {});
			const FPlayerMovementSnapshot Startup = Playback.GetSnapshot();
			assert(Startup.Movement.Style == CombatStyle && Startup.Movement.Forward.Command == CompletedAction);
			assert(Startup.Cursor && Startup.Cursor->bCyclic && Startup.Cursor->Clip.AnimationId == CombatReadyAnimation &&
				std::abs(Startup.Cursor->Frame - 0.7) < 0.001);
			Input.Forward = 1;
			Playback.ApplyRecordedInput(Input, 1.05, false, false);
			assert(Playback.GetSnapshot().Movement.Forward.Command == MotionCommand::RunForward);
		}
		CheckRecordedRunHandoff(Folder, World, MotionCommand::RunForward);
		{
			FPlayerMovement TurningPlayer;
			assert(TurningPlayer.Open(Folder, true));
			TurningPlayer.Advance(World, 1.0);
			FPlayerMovementInput Input{};
			Input.bEnabled = true;
			Input.bRun = true;
			TurningPlayer.ApplyRecordedInput(Input, 1.1, false, true);
			constexpr uint32_t TurnToHeading = 0x003D0009u;
			constexpr uint32_t StopBeforeTurn = 0x10000u;
			constexpr uint32_t East = 0x42B40000u;
			TurningPlayer.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00010001u,
				0, TurnToHeading, StopBeforeTurn, Half, East}), 1.2);
			TurningPlayer.Advance(World, 1.25);
			assert(TurningPlayer.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
			assert(TurningPlayer.GetSnapshot().Movement.Turn.Rate == 0.75f);

			Input.bRun = false;
			TurningPlayer.ApplyRecordedInput(Input, 1.3, false, true);
			TurningPlayer.Advance(World, 1.35);
			assert(TurningPlayer.GetSnapshot().Movement.Turn.Rate == 0.75f);

			TurningPlayer.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00020001u,
				0, TurnToHeading, StopBeforeTurn, Half, East}), 1.4);
			TurningPlayer.Advance(World, 1.45);
			assert(TurningPlayer.GetSnapshot().Movement.Turn.Rate == 0.5f);

			constexpr uint32_t MoveToPosition = 0x003D0007u;
			constexpr uint32_t ChargeTowards = 0x210u;
			constexpr uint32_t Fifteen = 0x41700000u;
			constexpr uint32_t TwiceNormalRunRate = 0x40000000u;
			TurningPlayer.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00030001u,
				0, MoveToPosition, StartCell, Ten, Fifteen, 0, ChargeTowards, Half, 0, Ten, Half, One, 0,
				TwiceNormalRunRate}), 1.5);
			TurningPlayer.Advance(World, 1.55);
			assert(TurningPlayer.GetSnapshot().Movement.Forward.Command == MotionCommand::RunForward);
			assert(TurningPlayer.GetSnapshot().Movement.Forward.Rate == 1.0f);
			TurningPlayer.Advance(World, 1.6);
			assert(TurningPlayer.GetSnapshot().Movement.Forward.Rate == 1.0f);
		}
		{
			FPlayerMovement Approach;
			assert(Approach.Open(Folder, true));
			Approach.Advance(World, 1.0);
			constexpr uint32_t TargetId = 0x80000001u;
			constexpr uint32_t Twelve = 0x41400000u;
			constexpr uint32_t MoveToObject = 0x003D0006u;
			constexpr uint32_t WalkTowardsUsingCylinders = 0x601u;
			Consume({CreateObjectMessageType, TargetId, 0x11,
				PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 4, StartCell, Ten, Twelve,
				0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			Approach.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00040001u, 0,
				MoveToObject, TargetId, StartCell, Ten, Twelve, 0, WalkTowardsUsingCylinders, One, 0,
				Ten, One, Ten, 0, One}), 1.0);
			assert(Approach.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);
			for (int Step = 1; Step <= 10; ++Step)
			{
				Approach.Advance(World, 1.0 + Step * 0.1);
				if (Approach.GetSnapshot().Position.Origin.Y >= 10.55f)
				{
					break;
				}
			}
			const FPlayerMovementSnapshot Arrived = Approach.GetSnapshot();
			assert(Arrived.Movement.Forward.Command == MotionCommand::Ready);
			assert(Arrived.Position.Origin.Y >= 10.5f && Arrived.Position.Origin.Y < 10.7f);
			Consume({DeleteObjectMessageType, TargetId, 1});
		}
		// An autonomous echo in the input backlog records the previous takeover.
		Consume({UpdateMotionMessageType, PlayerId, 0x00050001u, 0x00010000u, 0x003D0000u, 0});
		CheckRecordedRunHandoff(Folder, World, MotionCommand::WalkForward);
		AcCoreTest::CheckPlayerTeleportWithMissingLandblock(Folder, World);
		AcCoreTest::CheckPlayerTeleportAndObstacleMovement(Folder, World, EndCell, PropSetupId);
	}
	constexpr uint32_t TimingRunAnimation = 0x03000004u;
	AppendWords(Portal[TimingRunAnimation], {TimingRunAnimation, 0, 0, 2, 0, 0});
	Portal[MotionTableId].clear();
	AppendWords(Portal[MotionTableId], {MotionTableId, IdleStyle, 1, IdleStyle, MotionCommand::Ready, 2,
		0x003D0003u, 1, AnimationId, 0, 0, 0x41F00000u,
		0x003D0007u, 0x00010001u, TimingRunAnimation, 0, 1, 0x41F00000u, 0, One, 0,
		1, 0x003D000Du, 0x00020000u, 0, 0, 0xC1000000u, 0});
	constexpr uint32_t SkillTableId = 0x0E000004u;
	Portal[SkillTableId].clear();
	AppendWords(Portal[SkillTableId], {SkillTableId, 0x00010001u, 24, 0, 0,
		0, 0, 0, 0, 0, 1, 100, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0});
	AcCoreTest::AddNativeRemoteLightFixture(Portal, SetupId);
	WriteMovementDat(PortalPath, Portal);
	CheckNativeSmartBoxMovement(Folder, SetupId, StartCell, TimingRunAnimation);
	AcCoreTest::CheckPlayerMovementEnchantments(Folder, SetupId, StartCell, TimingRunAnimation);
	AcCoreTest::CheckNativeRemoteResidency(Folder, SetupId, StartCell, 0x12360001u);
	assert(std::filesystem::remove(PortalPath));
	assert(std::filesystem::remove(CellPath));
}

static void CheckResidentObjects(const std::filesystem::path& Path)
{
	using namespace AcCore;
	constexpr uint32_t SetupId = 0x02001234;
	constexpr uint32_t LandCell = 0x11220001;
	constexpr uint32_t Adjacent = LandCell + 8;
	WriteMovementDat(Path, {{SetupId, MakeCylinderSetup(SetupId)}});

	FDatContainer Dat;
	assert(Dat.Open(Path));
	FSphereTransitionWorld World({});
	FDatLandBlock Land{};
	Land.Id = 0x1122FFFF;
	World.AddLandBlock(Land);
	FResidentObjectCollision Resident(Dat);
	Resident.ChangeWorld(World);
	Resident.AddStatic(Adjacent, 0x1122FFFE, 0, {SetupId, {{24.1f, 2, 0}, 1}});
	Resident.Populate();
	FSphereTransitionInput Input{};
	Input.Start = {LandCell, {23.15f, 2, 0.5f}};
	Input.Target = {LandCell, {23.45f, 2, 0.5f}};
	Input.Sphere = {{0, 0, 0.4f}, 0.4f};
	assert(World.Sweep(Input).Position.Origin.X < Input.Target.Origin.X);
	Input.Start.Origin.Y = Input.Target.Origin.Y = 4;
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);

	FCreateObject Live;
	Live.Physics.Flags = PhysicsDescFlags::HasPosition;
	Live.Physics.SetupId = SetupId;
	Live.Physics.Position = {Adjacent, {24.1f, 4, 0}};
	Resident.UpdateLive(100, &Live);
	Resident.Flush();
	assert(World.Sweep(Input).Position.Origin.X < Input.Target.Origin.X);
	Live.Physics.State = 4;
	Resident.UpdateLive(100, &Live);
	Resident.Flush();
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
	Live.Physics.State = 0x30; // NoDraw and IgnoreCollisions without Ethereal.
	Resident.UpdateLive(100, &Live);
	Resident.Flush();
	assert(World.Sweep(Input).Position.Origin.X < Input.Target.Origin.X);
	Live.Physics.Position.Origin.Y = 7;
	Resident.UpdateLive(100, &Live);
	Resident.Flush();
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
	Input.Start.Origin.Y = Input.Target.Origin.Y = 7;
	assert(World.Sweep(Input).Position.Origin.X < Input.Target.Origin.X);
	constexpr uint32_t Player = 0x8;
	constexpr uint32_t Impenetrable = 0x00200000;
	Live.Weenie.DescriptionFlags = Player;
	Input.MovingDescriptionFlags = Player;
	Resident.UpdateLive(100, &Live);
	Resident.Flush();
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
	// #6499: players overlap unless either is impenetrable or both share player-killer or player-killer-lite status.
	constexpr uint32_t PlayerKiller = 0x20;
	constexpr uint32_t PlayerKillerLite = 0x02000000;
	const auto Passes = [&](uint32_t MovingFlags, uint32_t TargetFlags)
	{
		Live.Weenie.DescriptionFlags = TargetFlags;
		Input.MovingDescriptionFlags = MovingFlags;
		Resident.UpdateLive(100, &Live);
		Resident.Flush();
		return World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X;
	};
	assert(!Passes(Player | Impenetrable, Player));
	assert(!Passes(Player | PlayerKiller, Player | PlayerKiller));
	assert(Passes(Player | PlayerKiller, Player));
	assert(Passes(Player, Player | PlayerKiller));
	assert(!Passes(Player | PlayerKillerLite, Player | PlayerKillerLite));
	assert(Passes(Player | PlayerKiller, Player | PlayerKillerLite));
	assert(!Passes(Player, PlayerKiller));
	assert(!Passes(Player, Player | Impenetrable));
	Live.Physics.Flags |= PhysicsDescFlags::HasParent;
	Resident.UpdateLive(100, &Live);
	Resident.Flush();
	assert(World.Sweep(Input).Position.Origin.X == Input.Target.Origin.X);
}

int main()
{
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-dat-test-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	const std::filesystem::path Path = Folder / "synthetic.dat";
	CheckArchive(Path);
	CheckQualityTables(Path);
	CheckMovementAfterTeleport(Folder);
	CheckGeneratedScenery(Folder);
	CheckResidentObjects(Path);
	assert(std::filesystem::remove(Path));
	assert(std::filesystem::remove(Folder));
}

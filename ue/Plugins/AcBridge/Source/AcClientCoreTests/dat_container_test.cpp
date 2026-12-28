#include "DatTestFile.h"
#include "AcCore/AcDatLandScenery.h"
#include "DatMovementAfterTeleport.h"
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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <random>
#include <string>
#include <thread>

using AcCore::FDatContainer;
using AcCore::FDatEntry;
using AcCoreTest::AddEntry;
using AcCoreTest::AppendChain;
using AcCoreTest::AppendFloats;
using AcCoreTest::AppendWords;
using AcCoreTest::BlockSize;
using AcCoreTest::CheckMovementAfterTeleport;
using AcCoreTest::DirectorySize;
using AcCoreTest::MakeCylinderSetup;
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
		0, 200, 400, 0, 300, 100, 0, 0, 450, 1, 1, 2, 7}); // A curve that falls, and a trailing word.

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
		assert(Skill.Name == "X" && Skill.Description == "Tests" && Skill.Category == 1 && Skill.MinimumClass == 2 && Skill.Formula.SecondFactor == 3 && Skill.Formula.Divisor == 2);
		assert((Tables.TrainedExperience == std::vector<uint32_t>{0, 200, 400}));
		assert((Tables.SpecializedExperience == std::vector<uint32_t>{0, 300, 100}));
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

static void CheckSharedIndex(const std::filesystem::path& Path)
{
	// Another DAT set (retail, a custom server's) has an index of its own, also at the same path once replaced (#9608).
	const std::filesystem::path OtherPath = Path.parent_path() / (Path.stem().string() + "_other.dat");
	WriteMovementDat(Path, {{5, {1, 2, 3}}, {6, {4}}});
	WriteMovementDat(OtherPath, {{5, {9, 9, 9}}, {6, {4}}});
	std::vector<uint8_t> Bytes;
	{
		std::array<FDatContainer, 4> Readers;
		std::array<bool, 4> Opened{};
		std::vector<std::thread> Threads;
		for (size_t Index = 0; Index < Readers.size(); ++Index)
		{
			Threads.emplace_back([&Path, &Reader = Readers[Index], &bOpened = Opened[Index]]() { bOpened = Reader.Open(Path); });
		}
		for (std::thread& Thread : Threads)
		{
			Thread.join();
		}
		for (size_t Index = 0; Index < Readers.size(); ++Index)
		{
			assert(Opened[Index] && Readers[Index].FindEntry(5) == Readers[0].FindEntry(5));
		}
		FDatContainer Other;
		assert(Other.Open(OtherPath) && Other.FindEntry(5) != Readers[0].FindEntry(5));
		assert(Other.ReadBytes(5, Bytes) && (Bytes == std::vector<uint8_t>{9, 9, 9}));
		assert(Readers[0].ReadBytes(5, Bytes) && (Bytes == std::vector<uint8_t>{1, 2, 3}));

		const auto Written = std::filesystem::last_write_time(Path);
		WriteMovementDat(Path, {{7, {1, 2, 3}}, {8, {4}}});
		std::filesystem::last_write_time(Path, Written + std::chrono::seconds(2));
		FDatContainer Replaced;
		assert(Replaced.Open(Path) && !Replaced.FindEntry(5) && Replaced.ReadBytes(7, Bytes) && Bytes.size() == 3);
		assert(Readers[0].FindEntry(5) && !Readers[0].FindEntry(7));
		// A container that opens another file lets go of the first one's index; the others keep it.
		assert(Readers[1].Open(OtherPath) && Readers[1].FindEntry(5) == Other.FindEntry(5));
		assert(Readers[2].FindEntry(5) == Readers[0].FindEntry(5));
	}
	std::filesystem::remove(OtherPath);
}

static void CheckGeneratedScenery(const std::filesystem::path& Folder)
{
	using namespace AcCore;
	namespace OneTree = AcCoreTest::OneTree;
	constexpr uint32_t RegionId = 0x13000000;
	constexpr uint32_t SetupId = OneTree::SetupId;
	constexpr uint32_t SceneId = OneTree::SceneId;
	constexpr uint32_t LandId = OneTree::LandId;
	constexpr uint32_t ContactCell = 0x0602002F;
	const std::vector<uint8_t> Region = OneTree::MakeRegion();
	const std::vector<uint8_t> Land = OneTree::MakeLand();

	FDatReader RegionReader(Region.data(), Region.size());
	std::array<float, 256> Heights{};
	FDatSceneryLookup Lookup;
	std::vector<FDatAmbientProfile> Ambient;
	FDatLandBlock Block;
	assert(ReadDatRegionHeights(RegionReader, Heights) && ReadDatSceneryLookup(RegionReader, Lookup, Ambient));
	assert(Ambient.empty());
	assert(DecodeDatLandBlock(Land.data(), Land.size(), Block));
	const std::vector<uint8_t> SceneBytes = OneTree::MakeScene(0.8660254f);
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

	// What is drawn grows by the same rule.
	FDatLandScenery Drawn([&](uint32_t Id, std::vector<uint8_t>& OutBytes)
	{
		OutBytes = Id == RegionId ? Region : Id == SceneId ? SceneBytes : std::vector<uint8_t>{};
		return !OutBytes.empty();
	});
	const std::vector<FDatGrownObject> Grown = Drawn.Grow(Block, {});
	assert(Grown.size() == 1 && Grown[0].Object.Id == SetupId && Grown[0].Scale == Tree.Scale);
	assert(Grown[0].Object.Position.Origin.X == Frame.Origin.X && Grown[0].Object.Position.Origin.Z == Frame.Origin.Z);
	FDatBuilding Building;
	Building.Position.Origin = {130, 150, 0};
	assert(Drawn.Grow(Block, {Building}).empty()); // the land cell of the tree
	Building.Position.Origin.X = 100;
	assert(Drawn.Grow(Block, {Building}).size() == 1);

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
		// A record that breaks off after a building in the tree's land cell clears no cell, drawn or solid.
		std::vector<uint8_t> LandInfo;
		AppendWords(LandInfo, {LandId - 1, 0, 0, 0x10001u, 0x01000001u});
		AppendFloats(LandInfo, {130, 150, 0, 1, 0, 0, 0});
		AppendWords(LandInfo, {0, 0});
		FDatLandBlockInfo Info;
		assert(!DecodeDatLandBlockInfo(LandInfo.data(), LandInfo.size(), Info) && Info.Buildings.empty());
		WriteMovementDat(Folder / "client_cell_1.dat", {{LandId, Land}, {LandId - 1, LandInfo}});
		FPlayerMovementDat World;
		assert(World.Open(Folder) && World.PrepareCell(ContactCell));
		assert(World.GetWorld().Sweep(Input).SlidingNormal);
		WriteMovementDat(Folder / "client_cell_1.dat", {{LandId, Land}});
	}
	{
		Portal[SceneId] = OneTree::MakeScene(1.0f);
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
	CheckSharedIndex(Path);
	CheckMovementAfterTeleport(Folder);
	CheckGeneratedScenery(Folder);
	CheckResidentObjects(Path);
	assert(std::filesystem::remove(Path));
	assert(std::filesystem::remove(Folder));
}

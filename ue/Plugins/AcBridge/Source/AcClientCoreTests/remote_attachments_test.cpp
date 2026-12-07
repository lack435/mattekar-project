#include "DatTestFile.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"

#include <chrono>
#include <cmath>
#include <cstring>

static uint32_t FloatWord(float Value)
{
	uint32_t Word = 0;
	std::memcpy(&Word, &Value, sizeof(Word));
	return Word;
}

static void Frame(std::vector<uint8_t>& Bytes, float X, float Y, float Z)
{
	AcCoreTest::AppendWords(Bytes, {FloatWord(X), FloatWord(Y), FloatWord(Z), FloatWord(1), 0, 0, 0});
}

static std::vector<uint8_t> MakeSetup()
{
	using AcCoreTest::AppendWords;
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {0x02000001, 0, 1, 0x01000001, 2, 10, 0});
	Frame(Bytes, 0.25f, 0.5f, 0);
	AppendWords(Bytes, {11, 0xFFFFFFFF});
	Frame(Bytes, 0, 1, 0);
	AppendWords(Bytes, {0, 3, 0}); // Connections, placement count, placement key.
	Frame(Bytes, 2, 0, 3);
	AppendWords(Bytes, {0, 7}); // Placement hooks, next placement key.
	Frame(Bytes, 3, 0, 4);
	AppendWords(Bytes, {0, 101});
	Frame(Bytes, 4, 0, 5);
	AppendWords(Bytes, {0, 0, 1}); // Placement hooks, cylinders, sphere count.
	AppendWords(Bytes, {0, 0, FloatWord(0.25f), FloatWord(0.25f), FloatWord(1), FloatWord(0.25f),
		FloatWord(0.25f), FloatWord(0.5f)});
	Bytes.resize(Bytes.size() + 32); // Sorting and selection spheres.
	AppendWords(Bytes, {0, 0, 0x33000001, 0, 0, 0});
	return Bytes;
}

static void Observe(AcCore::FShadowState& World, const std::vector<uint32_t>& Words)
{
	AcCore::FInboundMessage Message;
	assert(World.Consume(reinterpret_cast<const uint8_t*>(Words.data()), Words.size() * 4, Message) ==
		AcCore::EInboundDecode::Decoded);
}

static void Object(AcCore::FShadowState& World, uint32_t Id, uint32_t Parent = 0, uint32_t Location = 10,
	float Scale = 1.0f, bool bQuarterTurn = false, uint32_t PlacementId = 0)
{
	using namespace AcCore;
	std::vector<uint32_t> Words{CreateObjectMessageType, Id, 0x11,
		PhysicsDescFlags::HasSetup | PhysicsDescFlags::HasScale | PhysicsDescFlags::HasAnimationFrame |
		(Parent ? PhysicsDescFlags::HasParent : PhysicsDescFlags::HasPosition), 0};
	Words.push_back(PlacementId);
	if (!Parent)
	{
		Words.insert(Words.end(), {0x12340001, FloatWord(10), FloatWord(20), FloatWord(30),
			FloatWord(bQuarterTurn ? 0.70710677f : 1.0f), 0, 0, FloatWord(bQuarterTurn ? 0.70710677f : 0.0f)});
	}
	Words.push_back(0x02000001);
	if (Parent)
	{
		Words.insert(Words.end(), {Parent, Location});
	}
	Words.insert(Words.end(), {FloatWord(Scale), 0, 0, 0, 0, 1, 0, 0, 0, Parent ? 1u : 0x10u, 0});
	Observe(World, Words);
}

int main()
{
	using namespace AcCore;
	using AcCoreTest::AppendWords;
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-attachments-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Folder);
	const std::vector<uint8_t> SetupBytes = MakeSetup();
	FDatSetup Setup;
	assert(DecodeDatSetup(SetupBytes.data(), SetupBytes.size(), Setup));
	assert(Setup.HoldingLocations.size() == 2 && Setup.HoldingLocations.at(10).PartId == 0);
	assert(Setup.DefaultScriptId == 0x33000001);
	assert(Setup.HoldingLocations.at(10).Frame.Origin.Y == 0.5f);
	assert(!DecodeDatSetup(SetupBytes.data(), 40, Setup) && Setup.HoldingLocations.empty());
	std::map<uint32_t, std::vector<uint8_t>> Portal{{0x02000001, SetupBytes},
		{0x0E000003, {}}, {0x0E000004, {}}, {0x0E000018, {}}, {0x13000000, {}}};
	AppendWords(Portal[0x0E000003], {0x0E000003});
	Portal[0x0E000003].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004], {0x0E000004, 0});
	AppendWords(Portal[0x0E000018], {0x0E000018});
	Portal[0x0E000018].resize(4 + 12 * 4);
	AppendWords(Portal[0x13000000], {0x13000000, 1, 3, 0});
	Portal[0x13000000].resize(16 + 32 + 256 * 4);
	assert(AcCoreTest::WriteMovementDat(Folder / "client_portal.dat", Portal));
	assert(AcCoreTest::WriteMovementDat(Folder / "client_cell_1.dat", {}));
	FShadowState World;
	Observe(World, {CreatePlayerMessageType, 100});
	Object(World, 100, 0, 10, 2.0f, true);
	Object(World, 200, 100, 10, 0.5f, false, 6);
	Object(World, 201, 200, 10, 1.0f, false, 7);
	Object(World, 300);
	Object(World, 301, 300, 11, 1.0f, false, 101);
	Object(World, 302, 300, 99);
	Object(World, 400, 999);
	Object(World, 500, 501);
	Object(World, 501, 500);
	FPlayerMovement Player;
	FRemoteMovement Movement;
	assert(Movement.Open(Folder, Player, World, 1.0));
	std::vector<FRemoteObjectAttachment> Attachments;
	Movement.CollectAttachments(World, Attachments);
	assert(Attachments.size() == 3);
	assert(Attachments[0].ObjectId == 200 && Attachments[0].ParentPart == 0);
	assert(Attachments[0].PlacementId == 0); // Missing requested Shield placement resolves to Default.
	assert(World.GetObjects().at(200).Description.Physics.AnimationFrameId == 6);
	assert(Attachments[0].PositionTimestamp == World.GetObjects().at(200).Description.Physics.Timestamps[0]);
	assert(Attachments[0].Position.CellId == 0x12340001);
	assert(std::abs(Attachments[0].Position.Origin.X - 9.5f) < 0.0001f);
	assert(std::abs(Attachments[0].Position.Origin.Y - 24.25f) < 0.0001f);
	assert(std::abs(Attachments[0].Position.Origin.Z - 36.0f) < 0.0001f);
	const FRetainedParts& Mounts = Attachments[0].ParticleMountParts;
	assert(Mounts.PartCount == 1 && Mounts.Poses.size() == 1);
	assert(Mounts.Poses[0].CellId == Attachments[0].Position.CellId);
	const FDatVector& Mount = Mounts.Poses[0].Frame.Origin;
	assert(std::abs(Mount.X - 9.5f) < 0.0001f);
	assert(std::abs(Mount.Y - 25.25f) < 0.0001f);
	assert(std::abs(Mount.Z - 37.5f) < 0.0001f);
	assert(Attachments[1].ObjectId == 201 && Attachments[1].ParentId == 200);
	assert(Attachments[1].PlacementId == 7);
	assert(std::abs(Attachments[1].ParticleMountParts.Poses.at(0).Frame.Origin.Y - 28.5f) < 0.0001f);
	assert(std::abs(Attachments[1].Position.Origin.X - 9.0f) < 0.0001f);
	assert(std::abs(Attachments[1].Position.Origin.Y - 25.5f) < 0.0001f);
	assert(Attachments[2].ObjectId == 301 && Attachments[2].ParentPart == 0xFFFFFFFF);
	assert(Attachments[2].PlacementId == 101);
	assert(std::abs(Attachments[2].Position.Origin.X - 10.0f) < 0.0001f);
	assert(std::abs(Attachments[2].Position.Origin.Y - 21.0f) < 0.0001f);
	Observe(World, {PickupEventMessageType, 200, 0x00020001});
	Movement.CollectAttachments(World, Attachments);
	assert(Attachments.size() == 1 && Attachments[0].ObjectId == 301);
	Movement.Reset();
	std::filesystem::remove_all(Folder);
}

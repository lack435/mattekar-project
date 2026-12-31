#include "AcNativeAppearance.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativePaletteStamps.h"
#include "AcNativeWorldFrame.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Map.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "../../AcClientCoreTests/DatTestFile.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <initializer_list>
#include <utility>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static bool ConsumePaletteObject(AcCore::FShadowState& World, uint32 Id, uint32 Setup, uint16 Dye,
	uint32 Wielder = 0, std::initializer_list<std::pair<uint8, uint16>> Parts = {})
{
	using namespace AcCoreTest;
	std::vector<uint8> Bytes;
	AppendWords(Bytes, {AcCore::CreateObjectMessageType, Id, 0x00000111u | (static_cast<uint32>(Parts.size()) << 24)});
	Bytes.insert(Bytes.end(), {1, 0, static_cast<uint8>(Dye), static_cast<uint8>(Dye >> 8), 1, 1});
	for (const auto& [Index, GfxOffset] : Parts)
	{
		Bytes.insert(Bytes.end(), {Index, static_cast<uint8>(GfxOffset), static_cast<uint8>(GfxOffset >> 8)});
	}
	Bytes.resize(Align(Bytes.size(), size_t(4)));
	AppendWords(Bytes, {AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		0x12340001, 0, 0, 0, 0x3F800000, 0, 0, 0, Setup, 0, 0, 0, 0, 1,
		Wielder ? 0x00068000u : 0u, 0, 1, Wielder ? 1u : 0x10u, 0});
	if (Wielder)
	{
		AppendWords(Bytes, {Wielder, 0x2, 0x800}); // Wielder, location, outerwear part-zero coverage.
	}
	AcCore::FInboundMessage Message;
	return World.Consume(Bytes.data(), Bytes.size(), Message) == AcCore::EInboundDecode::Decoded;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAppearancePublicationTest,
	"Mattekar.NativeCore.WorldPublication.Palettes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAppearancePublicationTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	constexpr uint32 Base = 0x04000001;
	constexpr uint32 Gfx = 0x01000001;
	constexpr uint32 Surface = 0x08000001;
	constexpr uint32 CrowdSetup = 0x02000001;
	constexpr uint32 PartsPerCreature = 9;
	std::map<uint32, std::vector<uint8>> Records;
	AppendWords(Records[CrowdSetup], {CrowdSetup, 0, PartsPerCreature});
	for (uint32 Part = 0; Part < PartsPerCreature; ++Part)
	{
		AppendWords(Records[CrowdSetup], {Gfx});
	}
	Records[CrowdSetup].resize(Records[CrowdSetup].size() + 23 * sizeof(uint32));
	for (uint32 Id : {Base, Base + 1, Base + 2})
	{
		AppendWords(Records[Id], {Id, 256});
		for (uint32 Index = 0; Index < 256; ++Index)
		{
			AppendWords(Records[Id], {0xFF000000u | ((Id & 0xFFu) << 16) | Index});
		}
	}
	AppendWords(Records[Surface], {2, 0x05000001, 0, 0, 0, 0x3F800000});
	AppendWords(Records[Surface + 1], {2, 0x05000001, Base + 10, 0, 0, 0x3F800000});
	AppendWords(Records[0x05000001], {0x05000001, 5});
	Records[0x05000001].push_back(0);
	AppendWords(Records[0x05000001], {1, 0x06000001});
	AppendWords(Records[0x06000001], {0x06000001, 6, 1, 1, 41, 1, 0, Base});
	for (uint32 Index = 0; Index < 2; ++Index)
	{
		AppendWords(Records[Gfx + Index], {Gfx + Index, 0});
		Records[Gfx + Index].push_back(1);
		AppendWords(Records[Gfx + Index], {Surface + Index});
	}
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("native-palette-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	TestTrue(TEXT("authored DAT fixture"), WriteMovementDat(Directory / "client_portal.dat", Records));
	AcCore::FShadowState World;
	const uint32 PlayerWords[]{AcCore::CreatePlayerMessageType, 100};
	AcCore::FInboundMessage Message;
	World.Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
	TestTrue(TEXT("player appearance"), ConsumePaletteObject(World, 100, Gfx, 2));
	TestTrue(TEXT("nonmatching original palette"), ConsumePaletteObject(World, 200, Gfx + 1, 2));
	TestTrue(TEXT("worn source"), ConsumePaletteObject(World, 300, Gfx, 2, 100));
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<FAcNativeAppearance> Appearance = MakeUnique<FAcNativeAppearance>();
	const FString DatDirectory(Directory.c_str());
	uint16 Teleport = 0;
	TestTrue(TEXT("world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport));
	Appearance->Apply(World, DatDirectory, *Frame);
	TestEqual(TEXT("one composed palette"), Frame->header.palette_count, 1u);
	TestEqual(TEXT("only matching part receives the palette"), Frame->header.pal_shift_count, 1u);
	TestEqual(TEXT("palette identity"), Frame->palettes[0].base_did, Base);
	TestEqual(TEXT("compact palette expands to runtime size"), Frame->palettes[0].num_colors, 2048u);
	TestEqual(TEXT("unmodified expanded color"), Frame->palettes[0].colors[7], 0xFF010000u);
	TestEqual(TEXT("replacement at nonzero source offset"), Frame->palettes[0].colors[8], 0xFF020001u);
	TestEqual(TEXT("palette reference names player"), Frame->pal_shifts[0].object_id, 100u);
	TestEqual(TEXT("palette-only worn item retains provenance"), Frame->header.part_swap_count, 1u);
	TestEqual(TEXT("source item"), Frame->part_swaps[0].source_item_id, 300u);
	TestEqual(TEXT("provenance keeps default mesh"), Frame->part_swaps[0].gfx_did, Gfx);
	TestTrue(TEXT("changed appearance in the same object instance"), ConsumePaletteObject(World, 100, Gfx, 3));
	TestTrue(TEXT("world rebuilds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport));
	Appearance->Apply(World, DatDirectory, *Frame);
	TestEqual(TEXT("same actor identity after appearance update"), Frame->objects[0].object_id, 100u);
	TestEqual(TEXT("updated colors invalidate cache"), Frame->palettes[0].colors[8], 0xFF030001u);
	TestTrue(TEXT("ambiguous worn source"), ConsumePaletteObject(World, 301, Gfx, 2, 100));
	TestTrue(TEXT("ambiguous-source world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport));
	Appearance->Apply(World, DatDirectory, *Frame);
	TestEqual(TEXT("ambiguous coverage does not guess provenance"), Frame->header.part_swap_count, 0u);
	TestTrue(TEXT("missing replacement"), ConsumePaletteObject(World, 100, Gfx, 4));
	TestTrue(TEXT("missing-data world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport));
	Appearance->Apply(World, DatDirectory, *Frame);
	TestEqual(TEXT("missing palette publishes no partial colors"), Frame->header.palette_count, 0u);
	TestEqual(TEXT("missing palette clears previous shifts"), Frame->header.pal_shift_count, 0u);

	AcCore::FShadowState Crowd;
	Crowd.Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
	TestTrue(TEXT("crowd player has a palette"), ConsumePaletteObject(Crowd, 100, Gfx, 2));
	constexpr uint32 FittingCreatures = (AC_BRIDGE_MAX_PAL_SHIFTS - 1) / PartsPerCreature;
	constexpr uint32 FirstCreature = 0x80000000;
	constexpr uint32 ClosestCreature = FirstCreature + FittingCreatures;
	for (uint32 Id = FirstCreature; Id <= ClosestCreature; ++Id)
	{
		if (!TestTrue(TEXT("crowd creature has a palette"), ConsumePaletteObject(Crowd, Id, CrowdSetup, 3)))
		{
			return false;
		}
	}
	if (!TestTrue(TEXT("crowd frame builds"), AcBuildNativeWorldFrame(Crowd, 100, *Frame, Teleport)))
	{
		return false;
	}
	for (uint32 Index = 1; Index < Frame->header.object_count; ++Index)
	{
		AcObject& Object = Frame->objects[Index];
		Object.origin.x = Object.object_id == ClosestCreature ? 1.0f : 128.0f;
	}
	Appearance->Apply(Crowd, DatDirectory, *Frame);
	TestTrue(TEXT("the crowd exceeds the shift budget"), (Frame->header.flags & AC_FRAME_PALETTES_TRUNCATED) != 0);
	TMap<uint32, uint32> ShiftsPerObject;
	for (uint32 Index = 0; Index < Frame->header.pal_shift_count; ++Index)
	{
		++ShiftsPerObject.FindOrAdd(Frame->pal_shifts[Index].object_id);
	}
	TestEqual(TEXT("player keeps its palette in a crowd"), ShiftsPerObject.FindRef(100), 1u);
	TestEqual(TEXT("the nearby creature keeps all of its shifts despite having the last ID"),
		ShiftsPerObject.FindRef(ClosestCreature), PartsPerCreature);
	TestEqual(TEXT("insufficient room drops a whole creature's shifts"),
		Frame->header.pal_shift_count, 1 + FittingCreatures * PartsPerCreature);
	TestEqual(TEXT("only objects with room for all shifts publish palette rows"),
		Frame->header.palette_count, 1 + FittingCreatures);
	Appearance.Reset();
	std::filesystem::remove_all(Directory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePreparedAppearanceTest,
	"Mattekar.NativeCore.WorldPublication.PreparedAppearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePreparedAppearanceTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	constexpr uint32 Base = 0x04000001;
	constexpr uint32 Gfx = 0x01000001;
	constexpr uint32 Setup = 0x02000001;
	std::map<uint32, std::vector<uint8>> Records;
	AppendWords(Records[Setup], {Setup, 0, 2, Gfx, Gfx});
	Records[Setup].resize(Records[Setup].size() + 23 * sizeof(uint32)); // Empty Setup sections and defaults.
	for (uint32 Id : {Base, Base + 1, Base + 2})
	{
		AppendWords(Records[Id], {Id, 256});
		for (uint32 Index = 0; Index < 256; ++Index)
		{
			AppendWords(Records[Id], {0xFF000000u | ((Id & 0xFFu) << 16) | Index});
		}
	}
	AppendWords(Records[0x08000001], {2, 0x05000001, 0, 0, 0, 0x3F800000});
	AppendWords(Records[0x05000001], {0x05000001, 5});
	Records[0x05000001].push_back(0);
	AppendWords(Records[0x05000001], {1, 0x06000001});
	AppendWords(Records[0x06000001], {0x06000001, 6, 1, 1, 41, 1, 0, Base});
	AppendWords(Records[Gfx], {Gfx, 0});
	Records[Gfx].push_back(1);
	AppendWords(Records[Gfx], {0x08000001});
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("native-prepared-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	const std::filesystem::path Dat = Directory / "client_portal.dat";
	TestTrue(TEXT("authored DAT fixture"), WriteMovementDat(Dat, Records));

	AcCore::FShadowState World;
	const uint32 PlayerWords[]{AcCore::CreatePlayerMessageType, 100};
	AcCore::FInboundMessage Message;
	World.Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
	TestTrue(TEXT("player"), ConsumePaletteObject(World, 100, Gfx, 2));
	TestTrue(TEXT("creature with a swapped part"), ConsumePaletteObject(World, 200, Setup, 3, 0, {{1, 7}}));
	AcCore::FCreateObject Retextured;
	Retextured.ObjectId = 300;
	Retextured.Physics.SetupId = Setup;
	Retextured.Appearance.TextureChanges = {
		{0, 0x05000001, 0x05000020},
		{1, 0x05000002, 0x05000020}, // Not a texture the part draws: dropped, unless its records cannot be read.
	};
	const FString DatDirectory(Directory.c_str());
	uint16 Teleport = 0;
	TUniquePtr<AcBridgeFrame> Expected = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TestTrue(TEXT("worlds build"), AcBuildNativeWorldFrame(World, 100, *Expected, Teleport) &&
		AcBuildNativeWorldFrame(World, 100, *Frame, Teleport));
	{
		FAcNativeAppearance Unprepared;
		Unprepared.Apply(World, DatDirectory, *Expected);
		FAcNativeAppearance Prepared;
		FCriticalSection Mutex;
		for (const auto& [Id, Object] : World.GetObjects())
		{
			Prepared.Prepare(Object.Description, DatDirectory, Mutex);
		}
		Prepared.Prepare(Retextured, DatDirectory, Mutex);
		// From here a record read fails, so Apply publishes the same frame only from what Prepare read.
		std::fstream File(Dat, std::ios::in | std::ios::out | std::ios::binary);
		const std::vector<char> Zeros(static_cast<size_t>(std::filesystem::file_size(Dat)));
		File.write(Zeros.data(), static_cast<std::streamsize>(Zeros.size()));
		File.close();
		TestTrue(TEXT("the DAT is blanked"), File.good());
		Prepared.Apply(World, DatDirectory, *Frame);
		const std::vector<AcCore::FTextureMapChange> Applied = Prepared.AppliedTextureChanges(Retextured, DatDirectory);
		TestEqual(TEXT("only the drawn texture's change is applied"), Applied.size(), size_t(1));
		TestTrue(TEXT("the drawn texture's change"), !Applied.empty() && Applied[0].PartIndex == 0);
	}
	TestEqual(TEXT("both objects have a palette"), Expected->header.palette_count, 2u);
	TestEqual(TEXT("the swap is published"), Expected->header.part_swap_count, 1u);
	TestEqual(TEXT("same palette count"), Frame->header.palette_count, Expected->header.palette_count);
	TestEqual(TEXT("same shift count"), Frame->header.pal_shift_count, Expected->header.pal_shift_count);
	TestEqual(TEXT("same swap count"), Frame->header.part_swap_count, Expected->header.part_swap_count);
	TestTrue(TEXT("same palettes"), FMemory::Memcmp(Frame->palettes, Expected->palettes,
		Expected->header.palette_count * sizeof(AcPalette)) == 0);
	TestTrue(TEXT("same shifts"), FMemory::Memcmp(Frame->pal_shifts, Expected->pal_shifts,
		Expected->header.pal_shift_count * sizeof(Expected->pal_shifts[0])) == 0);
	TestTrue(TEXT("same swaps"), FMemory::Memcmp(Frame->part_swaps, Expected->part_swaps,
		Expected->header.part_swap_count * sizeof(AcPartSwap)) == 0);
	std::filesystem::remove_all(Directory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePartSwapPublicationTest,
	"Mattekar.NativeCore.WorldPublication.PartSwaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePartSwapPublicationTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	constexpr uint32 Setup = 0x02000001;
	std::map<uint32, std::vector<uint8>> Records;
	AppendWords(Records[Setup], {Setup, 0, 2, 0x01000001, 0x01000002});
	Records[Setup].resize(Records[Setup].size() + 23 * sizeof(uint32)); // Empty Setup sections and defaults.
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("native-part-swaps-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	TestTrue(TEXT("authored Setup fixture"), WriteMovementDat(Directory / "client_portal.dat", Records));

	AcCore::FShadowState World;
	const uint32 PlayerWords[]{AcCore::CreatePlayerMessageType, 100};
	AcCore::FInboundMessage Message;
	World.Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
	TestTrue(TEXT("player carries an unchanged part"), ConsumePaletteObject(World, 100, 0x01000001, 2, 0, {{0, 1}}));
	TestTrue(TEXT("worn item supplies provenance"), ConsumePaletteObject(World, 300, 0x01000001, 2, 100));
	TestTrue(TEXT("creature has a final default and a true swap"),
		ConsumePaletteObject(World, 200, Setup, 2, 0, {{0, 3}, {0, 1}, {1, 4}}));
	TestTrue(TEXT("unavailable Setup has an explicit part"), ConsumePaletteObject(World, 201, Setup + 1, 2, 0, {{0, 5}}));
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 Teleport = 0;
	TestTrue(TEXT("world builds"), AcBuildNativeWorldFrame(World, 100, *Frame, Teleport));
	{
		FAcNativeAppearance Appearance;
		Appearance.Apply(World, FString(Directory.c_str()), *Frame);
	}

	TestEqual(TEXT("only genuine swaps and player provenance are published"), Frame->header.part_swap_count, 3u);
	TestEqual(TEXT("same-Gfx player part retains equipped source"), Frame->part_swaps[0].source_item_id, 300u);
	TestEqual(TEXT("same-Gfx player part retains default GfxObj"), Frame->part_swaps[0].gfx_did, 0x01000001u);
	TestEqual(TEXT("creature keeps its changed part only"), Frame->part_swaps[1].part_index, 1u);
	TestEqual(TEXT("creature replacement GfxObj"), Frame->part_swaps[1].gfx_did, 0x01000004u);
	TestEqual(TEXT("unknown base keeps explicit GfxObj"), Frame->part_swaps[2].gfx_did, 0x01000005u);
	std::filesystem::remove_all(Directory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeKeptLooksTest,
	"Mattekar.NativeCore.WorldPublication.KeptLooks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeKeptLooksTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	constexpr uint32 Base = 0x04000001;
	constexpr uint32 Gfx = 0x01000001; // Two models that draw the base palette, then one that does not.
	constexpr uint32 Setup = 0x02000001;
	constexpr uint32 Texture = 0x05000001;
	std::map<uint32, std::vector<uint8>> Records;
	AppendWords(Records[Setup], {Setup, 0, 2, Gfx, Gfx + 2});
	AppendWords(Records[Setup + 1], {Setup + 1, 0, 3, Gfx, Gfx, Gfx});
	for (uint32 Id : {Setup, Setup + 1})
	{
		Records[Id].resize(Records[Id].size() + 23 * sizeof(uint32)); // Empty Setup sections and defaults.
	}
	for (uint32 Id : {Base, Base + 1, Base + 2})
	{
		AppendWords(Records[Id], {Id, 256});
		for (uint32 Index = 0; Index < 256; ++Index)
		{
			AppendWords(Records[Id], {0xFF000000u | ((Id & 0xFFu) << 16) | Index});
		}
	}
	AppendWords(Records[0x08000001], {2, Texture, 0, 0, 0, 0x3F800000});
	AppendWords(Records[0x08000002], {2, Texture, Base + 10, 0, 0, 0x3F800000});
	AppendWords(Records[Texture], {Texture, 5});
	Records[Texture].push_back(0);
	AppendWords(Records[Texture], {1, 0x06000001});
	AppendWords(Records[0x06000001], {0x06000001, 6, 1, 1, 41, 1, 0, Base});
	for (uint32 Index = 0; Index < 3; ++Index)
	{
		AppendWords(Records[Gfx + Index], {Gfx + Index, 0});
		Records[Gfx + Index].push_back(1);
		AppendWords(Records[Gfx + Index], {Index < 2 ? 0x08000001u : 0x08000002u});
	}
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("native-kept-looks-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	TestTrue(TEXT("authored DAT fixture"), WriteMovementDat(Directory / "client_portal.dat", Records));
	const FString DatDirectory(Directory.c_str());

	const uint32 PlayerWords[]{AcCore::CreatePlayerMessageType, 100};
	AcCore::FInboundMessage Message;
	TOptional<AcCore::FShadowState> World;
	World.Emplace();
	World->Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
	TestTrue(TEXT("player"), ConsumePaletteObject(*World, 100, Gfx, 2));
	TestTrue(TEXT("creature"), ConsumePaletteObject(*World, 200, Setup, 2));

	TUniquePtr<FAcNativeAppearance> Kept = MakeUnique<FAcNativeAppearance>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcBridgeFrame> Expected = MakeUnique<AcBridgeFrame>();
	FAcNativePaletteStamps Stamps; // Frame's: the kept reader writes only the palettes Frame does not hold.
	// The one kept reader against one that has never seen the object, in this state of the world.
	auto PublishesLikeNew = [&](const TCHAR* What)
	{
		uint16 Teleport = 0;
		FAcNativeAppearance New;
		if (!TestTrue(What, AcBuildNativeWorldFrame(*World, 100, *Frame, Teleport) &&
			AcBuildNativeWorldFrame(*World, 100, *Expected, Teleport)))
		{
			return;
		}
		Kept->Apply(*World, DatDirectory, *Frame, &Stamps);
		New.Apply(*World, DatDirectory, *Expected);
		const auto& Header = Expected->header;
		TestEqual(What, Frame->header.palette_count, Header.palette_count);
		TestEqual(What, Frame->header.pal_shift_count, Header.pal_shift_count);
		TestEqual(What, Frame->header.part_swap_count, Header.part_swap_count);
		TestTrue(What, FMemory::Memcmp(Frame->palettes, Expected->palettes, Header.palette_count * sizeof(AcPalette)) == 0);
		TestTrue(What, FMemory::Memcmp(Frame->pal_shifts, Expected->pal_shifts,
			Header.pal_shift_count * sizeof(Expected->pal_shifts[0])) == 0);
		TestTrue(What, FMemory::Memcmp(Frame->part_swaps, Expected->part_swaps, Header.part_swap_count * sizeof(AcPartSwap)) == 0);
		const AcCore::FShadowObject& Creature = World->GetObjects().at(200);
		const std::vector<AcCore::FTextureMapChange>& Textures = Kept->AppliedTextureChanges(Creature, DatDirectory);
		const std::vector<AcCore::FTextureMapChange> NewTextures = New.AppliedTextureChanges(Creature.Description, DatDirectory);
		TestTrue(What, std::equal(Textures.begin(), Textures.end(), NewTextures.begin(), NewTextures.end(),
			[](const AcCore::FTextureMapChange& A, const AcCore::FTextureMapChange& B)
			{
				return A.PartIndex == B.PartIndex && A.OldTextureId == B.OldTextureId && A.NewTextureId == B.NewTextureId;
			}));
	};
	// The appearance message a running session gets when somebody dresses or dyes.
	uint16 Stamp = 0;
	auto Describe = [&](uint8 Dye, std::initializer_list<uint8> Textures, std::initializer_list<uint8> Parts)
	{
		std::vector<uint8> Bytes;
		AppendWords(Bytes, {AcCore::ObjectDescriptionUpdateMessageType, 200});
		Bytes.insert(Bytes.end(), {0x11, 1, static_cast<uint8>(Textures.size() / 5), static_cast<uint8>(Parts.size() / 3), 1, 0, Dye, 0, 1, 1});
		Bytes.insert(Bytes.end(), Textures);
		Bytes.insert(Bytes.end(), Parts);
		Bytes.resize(Align(Bytes.size(), size_t(4)));
		++Stamp;
		Bytes.insert(Bytes.end(), {1, 0, static_cast<uint8>(Stamp), 0}); // The instance the fixture creates.
		return World->Consume(Bytes.data(), Bytes.size(), Message) == AcCore::EInboundDecode::Decoded;
	};

	PublishesLikeNew(TEXT("first sight"));
	TestEqual(TEXT("the player and one part draw the palette"), Frame->header.pal_shift_count, 2u);
	PublishesLikeNew(TEXT("nothing changed"));
	{
		const uint32 Color = Frame->palettes[1].colors[8];
		Frame->palettes[1].colors[8] = ~Color;
		uint16 Teleport = 0;
		TestTrue(TEXT("world builds"), AcBuildNativeWorldFrame(*World, 100, *Frame, Teleport));
		Kept->Apply(*World, DatDirectory, *Frame, &Stamps);
		TestEqual(TEXT("a palette the frame holds is not written again"), Frame->palettes[1].colors[8], ~Color);
		Kept->Apply(*World, DatDirectory, *Frame);
		TestEqual(TEXT("one it is not known to hold is"), Frame->palettes[1].colors[8], Color);
	}

	TestTrue(TEXT("clothes message"), Describe(2, {}, {1, 2, 0}));
	PublishesLikeNew(TEXT("clothes"));
	TestEqual(TEXT("the new clothes show"), Frame->header.part_swap_count, 1u);
	TestEqual(TEXT("and take the palette"), Frame->header.pal_shift_count, 3u);

	TestTrue(TEXT("dye message"), Describe(3, {}, {1, 2, 0}));
	PublishesLikeNew(TEXT("dye"));
	TestEqual(TEXT("the new dye shows"), Frame->palettes[1].colors[8], 0xFF030001u);

	TestTrue(TEXT("texture message"), Describe(3, {0, 1, 0, 9, 0}, {1, 2, 0}));
	PublishesLikeNew(TEXT("texture"));
	TestEqual(TEXT("the new texture shows"), Kept->AppliedTextureChanges(World->GetObjects().at(200), DatDirectory).size(), size_t(1));

	TestTrue(TEXT("a creature drawn before it"), ConsumePaletteObject(*World, 150, Gfx, 2));
	PublishesLikeNew(TEXT("palettes move to other slots"));
	TestEqual(TEXT("the dyed creature's is in the next slot"), Frame->palettes[2].colors[8], 0xFF030001u);

	TestTrue(TEXT("undressed message"), Describe(3, {}, {}));
	PublishesLikeNew(TEXT("undressed"));
	TestEqual(TEXT("the clothes are gone"), Frame->header.part_swap_count, 0u);

	TestTrue(TEXT("another model"), ConsumePaletteObject(*World, 200, Setup + 1, 3));
	PublishesLikeNew(TEXT("model"));
	TestEqual(TEXT("all three parts of the new model"), Frame->header.pal_shift_count, 5u);

	// A recall or a new session: the same IDs in a world state of their own, read by the same worker.
	World.Emplace();
	World->Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
	TestTrue(TEXT("player again"), ConsumePaletteObject(*World, 100, Gfx, 3));
	TestTrue(TEXT("another creature with the same ID"), ConsumePaletteObject(*World, 200, Setup, 2, 0, {{0, 3}}));
	PublishesLikeNew(TEXT("new session"));
	TestEqual(TEXT("the new session's look"), Frame->header.part_swap_count, 1u);
	Kept.Reset();
	std::filesystem::remove_all(Directory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAppliedTextureChangesTest,
	"Mattekar.NativeCore.WorldPublication.AppliedTextureChanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAppliedTextureChangesTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	constexpr uint32 Setup = 0x02000009;
	constexpr uint32 GfxTwoSurf = 0x01000010;
	constexpr uint32 GfxOneSurf = 0x01000011;
	constexpr uint32 GfxSwapped = 0x01000012;
	constexpr uint32 SurfA = 0x08000010;
	constexpr uint32 SurfB = 0x08000011;
	constexpr uint32 TexA = 0x05000010;
	constexpr uint32 TexB = 0x05000011;
	constexpr uint32 TexNewA = 0x05000020;
	constexpr uint32 TexNewB = 0x05000021;
	std::map<uint32, std::vector<uint8>> Records;
	AppendWords(Records[Setup], {Setup, 0, 2, GfxTwoSurf, GfxOneSurf});
	Records[Setup].resize(Records[Setup].size() + 23 * sizeof(uint32));
	AppendWords(Records[SurfA], {2, TexA, 0, 0, 0, 0x3F800000});
	AppendWords(Records[SurfB], {2, TexB, 0, 0, 0, 0x3F800000});
	AppendWords(Records[GfxTwoSurf], {GfxTwoSurf, 0});
	Records[GfxTwoSurf].push_back(2);
	AppendWords(Records[GfxTwoSurf], {SurfA, SurfB});
	AppendWords(Records[GfxOneSurf], {GfxOneSurf, 0});
	Records[GfxOneSurf].push_back(1);
	AppendWords(Records[GfxOneSurf], {SurfB});
	AppendWords(Records[GfxSwapped], {GfxSwapped, 0});
	Records[GfxSwapped].push_back(2);
	AppendWords(Records[GfxSwapped], {SurfA, SurfA});
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("native-applied-tex-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	TestTrue(TEXT("authored DAT fixture"), WriteMovementDat(Directory / "client_portal.dat", Records));

	AcCore::FCreateObject Object;
	Object.ObjectId = 42;
	Object.Physics.SetupId = Setup;
	Object.Appearance.TextureChanges = {
		{0, TexA, TexNewA},
		{0, TexB, TexNewB},
		{1, TexA, TexNewA}, // Part 1 draws only SurfB (TexB), so this is a no-op as on 0x020007D7.
		{1, TexB, TexNewB},
		{5, TexB, TexNewB}, // Out-of-range part index.
	};
	const FString DatDirectory(Directory.c_str());
	{
		FAcNativeAppearance Appearance;
		const std::vector<AcCore::FTextureMapChange> Applied = Appearance.AppliedTextureChanges(Object, DatDirectory);
		TestEqual(TEXT("no-op texture changes on parts not drawing OldTextureId are dropped"), Applied.size(), size_t(3));
		if (Applied.size() == 3)
		{
			TestEqual(TEXT("part 0 TexA kept"), Applied[0].PartIndex, uint8(0));
			TestEqual(TEXT("part 0 TexA new"), Applied[0].NewTextureId, TexNewA);
			TestEqual(TEXT("part 0 TexB kept"), Applied[1].PartIndex, uint8(0));
			TestEqual(TEXT("part 1 TexB kept"), Applied[2].PartIndex, uint8(1));
		}

		// A swapped part uses the swapped GfxObj's surfaces (two surfaces sharing TexA emit two entries).
		Object.Appearance.AnimationPartChanges = {{1, GfxSwapped}};
		const std::vector<AcCore::FTextureMapChange> Swapped = Appearance.AppliedTextureChanges(Object, DatDirectory);
		TestEqual(TEXT("swapped part with two matching surfaces emits both"), Swapped.size(), size_t(4));

		// A zero-valued part swap removes the part (matching Apply), so its texture changes are dropped.
		Object.Appearance.AnimationPartChanges = {{1, 0}};
		const std::vector<AcCore::FTextureMapChange> Removed = Appearance.AppliedTextureChanges(Object, DatDirectory);
		TestEqual(TEXT("zero-valued part swap clears default part and drops its texture changes"), Removed.size(), size_t(2));
	}
	{
		// Without a readable DAT, raw changes pass through so nothing is dropped blind.
		FAcNativeAppearance NoDat;
		const std::vector<AcCore::FTextureMapChange> Fallback =
			NoDat.AppliedTextureChanges(Object, FString((Directory / "missing").c_str()));
		TestEqual(TEXT("missing DAT keeps raw texture changes"), Fallback.size(), Object.Appearance.TextureChanges.size());
	}
	std::filesystem::remove_all(Directory);
	return true;
}

#endif

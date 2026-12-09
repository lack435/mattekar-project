#include "AcNativeAppearance.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeWorldFrame.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Map.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "../../AcClientCoreTests/DatTestFile.h"

#include <chrono>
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

#endif

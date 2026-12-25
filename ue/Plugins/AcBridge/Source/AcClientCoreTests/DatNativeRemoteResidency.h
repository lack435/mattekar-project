#pragma once

#include "DatTestFile.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"

namespace AcCoreTest
{
	inline constexpr uint32_t RemoteResidencyLitSetup = 0x02000003u;
	inline constexpr uint32_t RemoteResidencyCollisionScriptType = 90;

	inline void AddNativeRemoteLightFixture(std::map<uint32_t, std::vector<uint8_t>>& Portal, uint32_t SetupId)
	{
		std::vector<uint8_t>& LightSetup = Portal[RemoteResidencyLitSetup];
		LightSetup = Portal.at(SetupId);
		LightSetup[0] = static_cast<uint8_t>(RemoteResidencyLitSetup);
		LightSetup[LightSetup.size() - 24] = 1;
		LightSetup.insert(LightSetup.end() - 20, 48, 0);
		constexpr uint32_t LightOffScript = 0x33000003u;
		constexpr uint32_t ScriptTable = 0x34000003u;
		PutWord(LightSetup, LightSetup.size() - 4, ScriptTable);
		AppendWords(Portal[ScriptTable], {ScriptTable, 1, RemoteResidencyCollisionScriptType, 1, 0x3F800000u, LightOffScript});
		AppendWords(Portal[LightOffScript], {LightOffScript, 1, 0, 0, 25, 0, 0});
	}

	inline void CheckNativeRemoteResidency(const std::filesystem::path& Folder, uint32_t SetupId,
		uint32_t SourceCell, uint32_t DestinationCell)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t ArrivingId = 0x80000001u;
		constexpr uint32_t ReplacedId = 0x80000002u;
		constexpr uint32_t DeletedId = 0x80000003u;
		constexpr uint32_t UnmodeledId = 0x80000004u;
		constexpr uint32_t MissingSetup = 0x0200DEADu;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Fourteen = 0x41600000u;
		constexpr uint32_t Eighteen = 0x41900000u;
		constexpr uint32_t TwentyTwo = 0x41B00000u;
		constexpr uint32_t One = 0x3F800000u;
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
		const auto Create = [&](uint32_t Id, uint32_t Cell, uint32_t Y, uint32_t BodySetup,
			double Time, uint32_t Instance = 1, uint32_t PhysicsState = 0x400, uint32_t StateStamp = 0)
		{
			Deliver({CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				PhysicsState, Cell, Ten, Y, 0, One, 0, 0, 0, BodySetup,
				0, StateStamp, 0, 0, Instance, 0, 0, 1, 0x10, 0}, Time);
		};
		const auto Teleport = [&](uint32_t Id, uint32_t Cell, uint32_t Y, uint32_t Stamp, double Time)
		{
			Deliver({UpdatePositionMessageType, Id, 0x70, Cell, Ten, Y, 0, One, (Stamp << 16) | 1, Stamp}, Time);
		};
		Deliver({CreatePlayerMessageType, PlayerId}, 1.0);
		Create(PlayerId, SourceCell, Ten, SetupId, 1.0);
		Create(ArrivingId, SourceCell, Fourteen, RemoteResidencyLitSetup, 1.0, 1, 0xC00);
		Create(ReplacedId, SourceCell, Eighteen, SetupId, 1.0);
		Create(DeletedId, SourceCell, TwentyTwo, SetupId, 1.0, 1, 0xC00);
		Create(UnmodeledId, SourceCell, TwentyTwo, MissingSetup, 1.0);
		assert(Remotes.Open(Folder, Player, World, 1.0));
		std::vector<FRemoteMovementSnapshot> Snapshots;
		const auto Find = [&](uint32_t Id) -> const FRemoteMovementSnapshot*
		{
			const auto Entry = std::find_if(Snapshots.begin(), Snapshots.end(),
				[Id](const FRemoteMovementSnapshot& Snapshot) { return Snapshot.ObjectId == Id; });
			return Entry == Snapshots.end() ? nullptr : &*Entry;
		};
		Teleport(UnmodeledId, DestinationCell, TwentyTwo, 1, 1.0);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(UnmodeledId) && Find(UnmodeledId)->Instance == 1 && Find(UnmodeledId)->bPlacementParked);

		Player.Advance(World, 1.0);
		Remotes.Advance(World, 1.0);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId) && Find(ArrivingId)->Position.CellId == SourceCell);
		assert(Find(ArrivingId)->bLightsActive);
		assert(Find(DeletedId) && !Find(DeletedId)->bLightsActive); // The requested light needs authored definitions.
		Deliver({PlayScriptTypeMessageType, ArrivingId, RemoteResidencyCollisionScriptType, One}, 1.01);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId)->bLightsActive); // A newly queued hook is executed in the next update.
		Remotes.Advance(World, 1.02);
		Deliver({VectorUpdateMessageType, ArrivingId, 0, 0, 0, 0, 0, 0, 0x00010001}, 1.03);
		Remotes.CollectSnapshots(Snapshots);
		assert(!Find(ArrivingId)->bLightsActive); // Unrelated state must not restore the original bit.

		Create(ArrivingId, SourceCell, Fourteen, RemoteResidencyLitSetup, 1.035, 1, 0xC00);
		Remotes.Advance(World, 1.036);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId) && !Find(ArrivingId)->bLightsActive); // A same-stamp refresh keeps the executed hook.
		Deliver({SetStateMessageType, ArrivingId, 0xC00, 0x00010001}, 1.04);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId)->bLightsActive);

		Deliver({PlayScriptTypeMessageType, ArrivingId, RemoteResidencyCollisionScriptType, One}, 1.041);
		Remotes.Advance(World, 1.042);
		Remotes.CollectSnapshots(Snapshots);
		assert(!Find(ArrivingId)->bLightsActive);
		Create(ArrivingId, SourceCell, Fourteen, RemoteResidencyLitSetup, 1.043, 1, 0xC00, 2);
		Remotes.Advance(World, 1.044);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId) && Find(ArrivingId)->bLightsActive); // A newer server state supersedes the hook.

		Teleport(ArrivingId, DestinationCell, Fourteen, 1, 1.05);
		Teleport(ReplacedId, DestinationCell, Eighteen, 1, 1.05);
		Teleport(DeletedId, DestinationCell, TwentyTwo, 1, 1.05);
		Remotes.CollectSnapshots(Snapshots);
		for (uint32_t Id : {ArrivingId, ReplacedId, DeletedId})
		{
			assert(Find(Id) && Find(Id)->Instance == 1 && Find(Id)->bPlacementParked);
		}
		assert(World.GetObjects().at(ArrivingId).Description.Physics.Position.CellId == DestinationCell);

		Create(ArrivingId, DestinationCell, Fourteen, RemoteResidencyLitSetup, 1.06);
		Create(UnmodeledId, DestinationCell, TwentyTwo, MissingSetup, 1.06, 2);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId) && Find(ArrivingId)->Instance == 1 && Find(ArrivingId)->bPlacementParked);
		assert(!Find(UnmodeledId));

		Teleport(ReplacedId, SourceCell, Eighteen, 2, 1.08);
		Deliver({DeleteObjectMessageType, DeletedId, 1}, 1.08);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ReplacedId) && !Find(ReplacedId)->bPlacementParked && Find(ReplacedId)->Position.CellId == SourceCell);
		assert(!Find(DeletedId));

		Teleport(PlayerId, DestinationCell, Ten, 1, 1.1);
		Player.Advance(World, 1.15);
		Remotes.Advance(World, 1.15);
		Remotes.CollectSnapshots(Snapshots);
		const FRemoteMovementSnapshot* Arrival = Find(ArrivingId);
		assert(Arrival && !Arrival->bPlacementParked && Arrival->Position.CellId == DestinationCell);
		assert(Arrival->Position.Origin.Y == 14.0f);
		assert(!Find(ReplacedId) || Find(ReplacedId)->Position.CellId != DestinationCell);
		assert(!Find(DeletedId));

		const uint32_t DistantCell = DestinationCell ^ 0x20000000u;
		const auto Away = World.UpdateObjectVisibility(DistantCell, 0, 2.0);
		for (const uint32_t Id : Away.Departed)
		{
			Remotes.ForgetObject(World, Id, 2.0);
		}
		Remotes.CollectSnapshots(Snapshots);
		assert(!Find(ArrivingId));
		const auto Back = World.UpdateObjectVisibility(DestinationCell, 0, 3.0);
		for (const uint32_t Id : Back.Returned)
		{
			FInboundMessage Restore{};
			Restore.ObjectId = Id;
			Remotes.Observe(World, Restore, 3.0, true);
		}
		Remotes.Advance(World, 3.0);
		Remotes.CollectSnapshots(Snapshots);
		assert(Find(ArrivingId) && Find(ArrivingId)->Position.CellId == DestinationCell);
	}

	/** #9564: a prepared object's creation, and a prepared motion, are observed without reading the DAT, which the caller's lock would hold up. */
	inline void CheckPreparedObjectReadsNothing(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t RunAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t PreparedId = 0x80000001u;
		constexpr uint32_t UnpreparedId = 0x80000002u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t One = 0x3F800000u;
		const std::filesystem::path Copy = Folder / "prepared";
		assert(std::filesystem::create_directory(Copy));
		for (const char* Name : {"client_portal.dat", "client_cell_1.dat"})
		{
			assert(std::filesystem::copy_file(Folder / Name, Copy / Name));
		}
		FShadowState World;
		FPlayerMovement Player;
		assert(Player.Open(Folder));
		const auto Consume = [&World](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Message, 1.0) == EInboundDecode::Decoded);
			return Message;
		};
		const auto Create = [&](uint32_t Id, uint32_t BodySetup)
		{
			return Consume({CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, BodySetup, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		};
		Consume({CreatePlayerMessageType, PlayerId});
		Create(PlayerId, SetupId);
		Player.Advance(World, 1.0);
		{
			FRemoteMovement Remotes;
			assert(Remotes.Open(Copy, Player, World, 1.0));
			Remotes.Advance(World, 1.0);
			const FInboundMessage Prepared = Create(PreparedId, SetupId);
			const FInboundMessage Unprepared = Create(UnpreparedId, RemoteResidencyLitSetup);
			Remotes.PrepareObject(World.GetObjects().at(PreparedId).Description);
			assert(WriteFile(Copy / "client_portal.dat",
				std::vector<uint8_t>(static_cast<size_t>(std::filesystem::file_size(Folder / "client_portal.dat")))));
			Remotes.Observe(World, Prepared, 1.1, true);
			Remotes.Observe(World, Unprepared, 1.1, true);
			Remotes.Advance(World, 1.15);
			std::vector<FRemoteMovementSnapshot> Snapshots;
			Remotes.CollectSnapshots(Snapshots);
			const auto IsAnimated = [&Snapshots](uint32_t Id)
			{
				return std::any_of(Snapshots.begin(), Snapshots.end(),
					[Id](const FRemoteMovementSnapshot& Snapshot) { return Snapshot.ObjectId == Id && Snapshot.Cursor; });
			};
			assert(IsAnimated(PreparedId));
			assert(!IsAnimated(UnpreparedId));
		}
		assert(std::filesystem::copy_file(Folder / "client_portal.dat", Copy / "client_portal.dat",
			std::filesystem::copy_options::overwrite_existing));
		{
			FRemoteMovement Remotes;
			assert(Remotes.Open(Copy, Player, World, 1.2));
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {UpdateMotionMessageType, PreparedId, 0x00010001u, 0, 0x003D0000u, 2u, 7u}); // Run forward.
			Remotes.PrepareMotion(Bytes.data(), Bytes.size());
			assert(WriteFile(Copy / "client_portal.dat",
				std::vector<uint8_t>(static_cast<size_t>(std::filesystem::file_size(Folder / "client_portal.dat")))));
			FInboundMessage Motion{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Motion, 1.2) == EInboundDecode::Decoded);
			Remotes.Observe(World, Motion, 1.2, true);
			Remotes.Advance(World, 1.25);
			std::vector<FRemoteMovementSnapshot> Snapshots;
			Remotes.CollectSnapshots(Snapshots);
			assert(std::any_of(Snapshots.begin(), Snapshots.end(), [&](const FRemoteMovementSnapshot& Snapshot)
			{
				return Snapshot.ObjectId == PreparedId && Snapshot.Cursor && Snapshot.Cursor->Clip.AnimationId == RunAnimation;
			}));
		}
		assert(std::filesystem::remove_all(Copy) == 3);
	}
}

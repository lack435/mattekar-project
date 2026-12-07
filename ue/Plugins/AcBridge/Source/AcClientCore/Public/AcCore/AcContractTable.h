#pragma once

// Engine-free. The portal's contract table (CContractTable) as retail's Contracts tab reads it, the tab's progress text,
// and its Abandon action. See re/wire/ui-journal.md, "The Contracts tab".
#include "AcCore/AcCoreApi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace AcCore
{
	class FDatContainer;

	/** The portal file DBObj::GetByEnum(0x17, 2, 0x10000010) resolves to. */
	inline constexpr uint32_t ContractTableDatId = 0x0E00001D;
	/**
	 * The largest record ReadContractTable reads (4 MiB). The player's table is about 95 KB (322 contracts); the cap
	 * leaves it ample room and refuses a corrupt record that declares a size the inflater would grow to.
	 */
	inline constexpr size_t MaxContractTableBytes = size_t{4} << 20;
	/** The longest string a contract may hold (16 KiB); the table's longest is under 200 bytes. */
	inline constexpr size_t MaxContractTextBytes = size_t{16} << 10;
	/** CM_Social::Event_AbandonContract: an ordered game action with the contract's id. */
	inline constexpr uint32_t AbandonContractActionType = 0x0316;

	/** One CContract. The strings are the client's narrow (ANSI code page) text, as the DAT holds them. */
	struct FContract
	{
		uint32_t Version = 0;
		uint32_t ContractId = 0;
		std::string Name;
		std::string Description;
		/** A narrow printf format for stage 4 and up ("%d/20 Tuskers"); empty for none. */
		std::string DescriptionProgress;
		std::string NpcStartName;
		std::string NpcEndName;
		/** The questflag_timer string is set: the contract is timed. */
		bool bTimed = false;
		/** The questflag_repeat_time string is set: a finished contract becomes available again. */
		bool bRepeatable = false;
		/** The cells of location_npc_start, location_npc_end and location_quest_area (0: none). */
		uint32_t NpcStartCell = 0;
		uint32_t NpcEndCell = 0;
		uint32_t QuestAreaCell = 0;
	};

	/** The record's bytes: its id, then a packable hash table of contracts by id. False when malformed. */
	AC_CORE_API bool DecodeContractTable(const uint8_t* Bytes, size_t Size, std::map<uint32_t, FContract>& OutContracts);
	AC_CORE_API bool ReadContractTable(const FDatContainer& Portal, std::map<uint32_t, FContract>& OutContracts);

	/**
	 * A stage's progress text from description_progress, which retail passes to a narrow sprintf with the one argument
	 * Count. Never a printf: each "%d" is Count and "%%" is "%"; anything else, another conversion included, is copied
	 * as it stands.
	 */
	AC_CORE_API std::string FormatContractProgress(std::string_view Format, int64_t Count);

	AC_CORE_API std::array<uint8_t, 16> EncodeAbandonContract(uint32_t Sequence, uint32_t ContractId);
}

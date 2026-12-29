#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcDatDownloadMessages.h"

// Engine-free (ADR 0059 section 2). A server patches DATs at login over DDD (re/wire/login-messages.md); the
// native backend keeps those records in a Mattekar-owned overlay, one folder per server, and never writes the
// player's DATs (#7539). FDatContainer::Open lays the active overlay over the DAT of the same file name.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace AcCore
{
	/** The DATs a server patches, each named by its DDD file stamp. */
	enum class EDatOverlayFile : uint8_t
	{
		Portal,
		Cell,
		Language,
	};
	constexpr size_t DatOverlayFileCount = 3;
	/** The record id that holds a DAT's installed iteration set. */
	constexpr uint32_t DatIterationRecordId = 0xFFFF0001u;
	/** Names the server folder the last activation used, so the cookless export reads the same overlay. */
	constexpr const char* DatOverlayLastServerFileName = "last-server";

	/** What changed in one DAT's overlay since a generation a reader last saw. */
	struct FDatOverlayChanges
	{
		uint64_t Generation = 0;
		/** The active overlay itself changed (another server, or none) since then: treat every record as changed. */
		bool bReset = false;
		/** Ids stored or purged since then, ascending, each once. */
		std::vector<uint32_t> Ids;
	};

	/** The DAT a DDD file stamp names; false for one the overlay does not keep (the high-resolution DAT). */
	AC_CORE_API bool FindDatOverlayFile(uint64_t DatFileStamp, EDatOverlayFile& OutFile);
	AC_CORE_API uint64_t GetDatOverlayFileStamp(EDatOverlayFile File);
	/** client_portal.dat, client_cell_1.dat or client_local_English.dat. */
	AC_CORE_API const char* GetDatOverlayDatName(EDatOverlayFile File);
	/** A folder name for the server the player connected to: host and port, lowercase, filesystem-safe. */
	AC_CORE_API std::string MakeDatOverlayServerKey(const std::string& Host, uint16_t Port);
	/** Where ActivateDatOverlay keeps an overlay; empty for a key that would lead elsewhere. */
	AC_CORE_API std::filesystem::path FindDatOverlayDirectory(const std::filesystem::path& Root,
		const std::string& ServerKey, const std::string& BaseSourceKey = {});
	/** The highest iteration in the installed DAT's own iteration set, without any overlay; 0 when unreadable. */
	AC_CORE_API uint32_t ReadInstalledDatIteration(const std::filesystem::path& DatPath);

	/**
	 * Load (creating it when absent) the overlay in Root/ServerKey, read each installed DAT's iteration set from
	 * DatDirectory and make it the overlay FDatContainer::Open applies. A base key scopes the overlay to
	 * Root/ServerKey/dat-sources/BaseSourceKey. Only legacy activations update Root/last-server.
	 * Records a crash left half-written are cut off. False leaves no overlay active.
	 */
	AC_CORE_API bool ActivateDatOverlay(const std::filesystem::path& Root, const std::string& ServerKey,
		const std::filesystem::path& DatDirectory, const std::string& BaseSourceKey = {});
	AC_CORE_API void DeactivateDatOverlay();
	AC_CORE_API bool IsDatOverlayActive();
	AC_CORE_API std::filesystem::path GetActiveDatOverlayDirectory();

	/** Append to the active overlay; false when none is active or the write failed. */
	AC_CORE_API bool StoreDatOverlayRecord(EDatOverlayFile File, uint32_t Id, uint32_t Iteration, bool bCompressed,
		const uint8_t* Bytes, size_t Size);
	/** Store a 0xF7E2 record, skipping bookkeeping and unsupported DATs. False on write failure. */
	AC_CORE_API bool StoreDatDownload(const FDddData& Data);
	AC_CORE_API bool PurgeDatOverlayRecord(EDatOverlayFile File, uint32_t Id, uint32_t Iteration);
	AC_CORE_API bool ApplyDatOverlayIteration(EDatOverlayFile File, uint32_t Iteration);

	/** The installed DAT's iteration set together with the overlay's applied iterations; empty while none is active. */
	AC_CORE_API std::vector<FDddIterationSpan> GetEffectiveDatIterations(EDatOverlayFile File);
	/** The highest effective iteration, 0 while no overlay is active. */
	AC_CORE_API uint32_t GetEffectiveDatIteration(EDatOverlayFile File);
	/** Rises with every activation and every record the overlay applies; never falls in a process. */
	AC_CORE_API uint64_t GetDatOverlayGeneration(EDatOverlayFile File);
	AC_CORE_API FDatOverlayChanges CollectDatOverlayChanges(EDatOverlayFile File, uint64_t SinceGeneration);

	enum class EDatOverlayRecord : uint8_t
	{
		Absent,
		Purged,
		Invalid,
		Available,
	};
	/** Read one current world record without reopening and indexing the installed DAT. */
	AC_CORE_API EDatOverlayRecord ReadWorldDatOverlayRecord(uint32_t Id, std::vector<uint8_t>& OutBytes);
	/** Read one current overlay record, bounded before inflation. */
	AC_CORE_API EDatOverlayRecord ReadDatOverlayRecord(EDatOverlayFile File, uint32_t Id,
		std::vector<uint8_t>& OutBytes, size_t MaxBytes);
	/** The current overlay's record ids (including purges) for one DAT, ascending. */
	AC_CORE_API std::vector<uint32_t> GetDatOverlayIds(EDatOverlayFile File);
	/** The current overlay's record ids (including purges) in this landblock. */
	AC_CORE_API std::vector<uint32_t> GetWorldDatOverlayIds(uint32_t Block);

	enum class EWorldDatRequest : uint8_t
	{
		Unavailable,
		Pending,
		Failed,
		Available,
	};
	/** Only the running native world session drains requests. Callers must establish a DAT miss first. */
	AC_CORE_API EWorldDatRequest RequestWorldDatRecord(uint32_t Id);
	AC_CORE_API EWorldDatRequest GetWorldDatRequest(uint32_t Id);
	AC_CORE_API bool AreWorldDatRequestsEnabled();
	AC_CORE_API void EnableWorldDatRequests(bool bEnabled);
	AC_CORE_API std::vector<FDddWorldRequest> TakeWorldDatRequests();
	/** A terminal server error only matches an issued request for the same qualified id. */
	AC_CORE_API bool FailWorldDatRequest(uint32_t Type, uint32_t Id);

	/** Retail's answer to the interrogation: each overlay DAT's effective iterations, none while no overlay is active. */
	AC_CORE_API FDddInterrogationResponse MakeDatOverlayInterrogationResponse(uint32_t ClientLanguage);

	/**
	 * Retail's pending downloads (CLCache::OnBeginDDD, RemovePendingDownload): BeginDDD lists the missing iterations
	 * and their records, each 0xF7E2 record is stored in the active overlay and struck from its iteration, and an
	 * iteration whose list empties is applied. The client answers EndDDD once nothing is pending.
	 *
	 * A record carries the iteration its DAT entry was last changed in, not the offered iteration that lists it:
	 * a server sends a record listed by several iterations once, at its newest. So a record satisfies each pending
	 * iteration of its DAT up to its own iteration, and none after it.
	 */
	class FDddPatchTracker final
	{
	public:
		/** Purge the listed records and apply the iterations that download nothing. */
		AC_CORE_API void Begin(const FDddBegin& Message);
		/**
		 * Store one record. A record that arrives before BeginDDD still counts. True when it made progress: it
		 * struck a pending record, or (before BeginDDD) it is new or newer than one that arrived early.
		 */
		AC_CORE_API bool Receive(const FDddData& Data);
		bool HasBegun() const { return bBegun; }
		bool IsComplete() const { return bBegun && !bFailed && Pending.empty(); }
		/** An overlay write failed: the patch cannot be applied, so the negotiation must not end as if it had been. */
		bool HasFailed() const { return bFailed; }
		AC_CORE_API size_t GetPendingCount() const;
		uint32_t GetReceivedCount() const { return ReceivedCount; }

	private:
		struct FPendingIteration
		{
			uint64_t DatFileStamp = 0;
			uint32_t Iteration = 0;
			std::set<uint32_t> Ids;
		};
		void ApplyCompletedIterations();
		/** A record that arrived before BeginDDD at Iteration or later. */
		bool HasEarlyRecord(uint64_t DatFileStamp, uint32_t Id, uint32_t Iteration) const;

		std::vector<FPendingIteration> Pending;
		/** Records that arrived before BeginDDD, each at the newest iteration it arrived at. */
		std::map<std::pair<uint64_t, uint32_t>, uint32_t> EarlyRecords;
		uint32_t ReceivedCount = 0;
		bool bBegun = false;
		bool bFailed = false;
	};
}

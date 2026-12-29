#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcSha256.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Engine-free (ADR 0059 section 2). A server may publish the DAT records it changed on a web server ("overlay
// protocol, version 1", #10013): a manifest that lists every record with its length and SHA-256, and the records.
// This reads the manifest and lays a complete set into the server's DAT overlay (AcDatOverlay.h), which drawing,
// collision and Setup's world preparation already read. Fetching is the caller's.
namespace AcCore
{
	constexpr size_t MaximumServerManifestBytes = 4u * 1024u * 1024u;
	constexpr size_t MaximumServerRecords = 65536;
	constexpr uint32_t MaximumServerRecordBytes = 8u * 1024u * 1024u;
	constexpr uint64_t MaximumServerRecordSetBytes = 512ull * 1024u * 1024u;
	constexpr size_t MaximumServerDeletions = 16384;
	/** What a served record carries before its data: u16 flags (0), u16 version, u32 iteration. */
	constexpr size_t ServerRecordHeaderSize = 8;

	/** The DAT the manifest names for a line. */
	enum class EServerRecordDat : uint8_t
	{
		/** No DAT line came before it: worked out from the id. */
		Unstated,
		Portal,
		Cell,
		Language,
		/** A DAT the client does not lay records over; its lines count and are not used. */
		Unused,
	};

	struct FServerRecord
	{
		uint32_t Id = 0;
		uint32_t Iteration = 0;
		/** The data's length, without the served header. */
		uint32_t Size = 0;
		uint16_t Version = 0;
		EServerRecordDat Dat = EServerRecordDat::Unstated;
		/** Of the served header and the data. */
		FSha256Digest Digest{};
		/** Where the served record starts in the one download of all records. */
		uint64_t BundleOffset = 0;
	};

	/** The original game's records whose id agrees with Id in the bits of Mask are gone. */
	struct FServerDeletion
	{
		uint32_t Id = 0;
		uint32_t Mask = 0xFFFFFFFFu;
		EServerRecordDat Dat = EServerRecordDat::Unstated;
	};

	struct FServerManifest
	{
		/** Of the manifest's own bytes: names this version of the set. */
		FSha256Digest Digest{};
		std::string WorldName;
		/** The server offers every record in one download; Bundle* describe it. */
		bool bHasBundle = false;
		uint64_t BundleSize = 0;
		FSha256Digest BundleDigest{};
		/** The iterations the finished set reports, by EDatOverlayFile; 0 where the manifest names none. */
		std::array<uint32_t, DatOverlayFileCount> ReleaseIterations{};
		std::vector<FServerRecord> Records;
		std::vector<FServerDeletion> Deletions;
	};

	/**
	 * Read a whole manifest. False, with the reason in OutError, for one that is cut off, contradicts itself or is
	 * over a limit above: nothing of it may be used then. Unknown lines are skipped.
	 */
	AC_CORE_API bool DecodeServerManifest(const uint8_t* Bytes, size_t Size, FServerManifest& OutManifest,
		std::string& OutError);

	/** The complete set an overlay folder holds. */
	struct FInstalledServerRecords
	{
		FSha256Digest ManifestDigest{};
		/** Unix time the set was completed. */
		int64_t InstalledAt = 0;
	};
	/**
	 * False when the folder holds no complete set. Reads a few lines, whatever the set's size. Undoes an install a
	 * crash interrupted, so the set before it counts again; call it only while no install runs on the folder and
	 * its overlay is not active.
	 */
	AC_CORE_API bool ReadInstalledServerRecords(const std::filesystem::path& Directory, FInstalledServerRecords& OutInstalled);

	/**
	 * One manifest's records on their way into an overlay folder. Begin finds what is missing, Receive checks and
	 * keeps each fetched record beside the overlay (so a broken download goes on where it stopped, also after a
	 * restart), and Finish lays the set into the overlay only once every record is there. The overlay must not be
	 * active, and only one install may work on a folder at a time; calls come from one thread at a time.
	 */
	class FServerRecordInstall final
	{
	public:
		/** DatDirectory holds the player's own DATs, which decide the DAT of an unstated id and what deletions hit. */
		AC_CORE_API bool Begin(const FServerManifest& InManifest, const std::filesystem::path& InDirectory,
			const std::filesystem::path& InDatDirectory, std::string& OutError);
		/** Indices into the manifest's records still to fetch, ascending. */
		AC_CORE_API std::vector<size_t> GetMissing() const;

		enum class EReceive : uint8_t
		{
			Kept,
			/** Not the record the manifest lists: fetch it again. */
			Mismatch,
			/** It could not be written: the install cannot go on. */
			WriteFailed,
		};
		/** One served record, header included. */
		AC_CORE_API EReceive Receive(size_t RecordIndex, const uint8_t* Bytes, size_t Size);
		/**
		 * Lay the complete set into the overlay: afterwards it holds the manifest's records and deletions, and every
		 * other record reads as the player's own DAT has it. On failure the overlay is as it was before.
		 */
		AC_CORE_API bool Finish(std::string& OutError);

	private:
		enum class ESource : uint8_t
		{
			Missing,
			/** The overlay already holds it. */
			Overlay,
			Download,
			/** For a DAT the client does not lay records over. */
			Unneeded,
		};
		struct FPlanned
		{
			ESource Source = ESource::Missing;
			EDatOverlayFile File = EDatOverlayFile::Portal;
			uint64_t DownloadOffset = 0;
		};

		bool OpenDownload(std::string& OutError);
		/** The iteration a DAT reports with this set, as far as the manifest says. */
		uint32_t FindReleaseIteration(EDatOverlayFile File) const;

		FServerManifest Manifest;
		std::filesystem::path Directory;
		std::filesystem::path DatDirectory;
		std::vector<FPlanned> Planned;
		uint64_t DownloadLength = 0;
	};
}

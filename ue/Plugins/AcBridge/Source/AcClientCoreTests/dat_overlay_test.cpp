#include "DatTestFile.h"

#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcDatOverlay.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#pragma comment(lib, "advapi32.lib")
#endif

using AcCore::ActivateDatOverlay;
using AcCore::ApplyDatOverlayIteration;
using AcCore::CollectDatOverlayChanges;
using AcCore::DatIterationRecordId;
using AcCore::DatOverlayLastServerFileName;
using AcCore::DddDataMessageType;
using AcCore::DeactivateDatOverlay;
using AcCore::DecodeDddData;
using AcCore::DecodeDddInterrogationResponse;
using AcCore::EDatOverlayFile;
using AcCore::EncodeDddInterrogationResponse;
using AcCore::FDatContainer;
using AcCore::FDatOverlayChanges;
using AcCore::FDddBegin;
using AcCore::FDddData;
using AcCore::FDddInterrogationResponse;
using AcCore::FDddIterationSpan;
using AcCore::FDddPatchTracker;
using AcCore::FDddTaggedIterations;
using AcCore::GetDatOverlayGeneration;
using AcCore::GetEffectiveDatIteration;
using AcCore::IsDatOverlayActive;
using AcCore::MakeDatOverlayInterrogationResponse;
using AcCore::MakeDatOverlayServerKey;
using AcCore::ReadInstalledDatIteration;
using AcCore::StoreDatOverlayRecord;
using AcCoreTest::AppendWords;

static constexpr uint64_t PortalStamp = 1ull << 32u;

#if defined(_WIN32)
// The account running the test as icacls takes it ("*S-1-..."): a CI runner's service account has no
// USERDOMAIN\USERNAME that icacls can resolve.
static std::string CurrentAccountForIcacls()
{
	HANDLE Token = nullptr;
	assert(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token));
	DWORD Size = 0;
	GetTokenInformation(Token, TokenUser, nullptr, 0, &Size);
	std::vector<uint8_t> Buffer(Size);
	assert(GetTokenInformation(Token, TokenUser, Buffer.data(), Size, &Size));
	CloseHandle(Token);
	char* Text = nullptr;
	assert(ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(Buffer.data())->User.Sid, &Text));
	const std::string Account = std::string("*") + Text;
	LocalFree(Text);
	return Account;
}
#endif

static std::vector<uint8_t> ReadAll(const std::filesystem::path& Path)
{
	std::ifstream Input(Path, std::ios::binary);
	return std::vector<uint8_t>(std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>());
}

// A 0xF7E2 message as the server sends it: packed, a one-byte compressed flag, a length counting itself.
static std::vector<uint8_t> DataMessage(uint32_t Id, uint32_t Iteration, bool bCompressed, const std::vector<uint8_t>& Contents)
{
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {DddDataMessageType, static_cast<uint32_t>(PortalStamp), static_cast<uint32_t>(PortalStamp >> 32u),
		6u, Id, Iteration});
	Bytes.push_back(static_cast<uint8_t>(bCompressed ? 1u : 0u));
	AppendWords(Bytes, {3u, static_cast<uint32_t>(Contents.size() + 4u)});
	Bytes.insert(Bytes.end(), Contents.begin(), Contents.end());
	return Bytes;
}

static FDddData Decode(const std::vector<uint8_t>& Message)
{
	FDddData Data;
	const bool bDecoded = DecodeDddData(Message.data(), Message.size(), Data);
	assert(bDecoded);
	(void)bDecoded;
	return Data;
}

static std::vector<FDddTaggedIterations> InterrogationRoundTrip()
{
	std::vector<uint8_t> Encoded;
	const bool bEncoded = EncodeDddInterrogationResponse(MakeDatOverlayInterrogationResponse(2u), Encoded);
	FDddInterrogationResponse Decoded;
	const bool bDecoded = DecodeDddInterrogationResponse(Encoded.data(), Encoded.size(), Decoded);
	assert(bEncoded && bDecoded && Decoded.ClientLanguage == 2u && Decoded.WireSecondIterationList.empty() &&
		Decoded.WireFinalWord == 0u);
	(void)bEncoded;
	(void)bDecoded;
	return Decoded.InstalledIterations;
}

static bool HasSpans(const std::vector<FDddTaggedIterations>& Lists, std::initializer_list<FDddIterationSpan> Spans)
{
	if (Lists.size() != 1 || Lists[0].DatFileStamp != PortalStamp || Lists[0].Iterations.size() != Spans.size())
	{
		return false;
	}
	size_t Index = 0;
	for (const FDddIterationSpan& Span : Spans)
	{
		const FDddIterationSpan& Actual = Lists[0].Iterations[Index++];
		if (Actual.FirstIteration != Span.FirstIteration || Actual.Count != Span.Count)
		{
			return false;
		}
	}
	return true;
}

int main()
{
	const std::filesystem::path Root = std::filesystem::temp_directory_path() /
		("ac_dat_overlay_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	const std::filesystem::path DatDirectory = Root / "dat";
	const std::filesystem::path OverlayRoot = Root / "dat-overlay";
	std::filesystem::create_directories(DatDirectory);
	const std::filesystem::path PortalPath = DatDirectory / "client_portal.dat";

	// The installed portal DAT is at iteration 5: its iteration record is the set {1..5} (count, -count, first).
	std::vector<uint8_t> IterationRecord;
	AppendWords(IterationRecord, {5u, 0u - 5u, 1u});
	AcCoreTest::WriteMovementDat(PortalPath, {
		{0x06000001u, {1, 2, 3}},
		{0x06000002u, {4, 5}},
		{0x06000003u, {9}},
		{DatIterationRecordId, IterationRecord},
	});
	const std::vector<uint8_t> InstalledBytes = ReadAll(PortalPath);

	{
		std::vector<uint8_t> Bytes;
		assert(FDatContainer::ReadInstalledRecord(PortalPath, 0x06000002u, Bytes) && (Bytes == std::vector<uint8_t>{4, 5}));
		assert(!FDatContainer::ReadInstalledRecord(PortalPath, 0x06000002u, Bytes, 1) && Bytes.empty());
		assert(!FDatContainer::ReadInstalledRecord(PortalPath, 0x06000004u, Bytes) && Bytes.empty());
		// The set's highest, 0 for a missing DAT.
		assert(ReadInstalledDatIteration(PortalPath) == 5u);
		assert(ReadInstalledDatIteration(DatDirectory / "client_cell_1.dat") == 0u);
	}

	{
		// Dark Destiny is told by its own scenery, not by a high iteration, which any custom server may have (#9037).
		const std::filesystem::path CustomPath = DatDirectory / "custom_portal.dat";
		std::vector<uint8_t> CustomIterations;
		AppendWords(CustomIterations, {15000u, 0u - 15000u, 1u});
		std::vector<uint8_t> OtherSetup;
		AppendWords(OtherSetup, {0x02002240u, 4u, 1u, 0x01002240u});
		AcCoreTest::WriteMovementDat(CustomPath, {
			{0x02002240u, OtherSetup}, {DatIterationRecordId, CustomIterations}});
		assert(ReadInstalledDatIteration(CustomPath) == 15000u);
		assert(!AcCore::IsDarkDestinyPortalDat(CustomPath));

		const std::filesystem::path DarkDestinyPath = DatDirectory / "dark_destiny_portal.dat";
		std::vector<uint8_t> DarkDestinySetup;
		AppendWords(DarkDestinySetup, {0x02002240u, 4u, 1u, 0x01005AE3u});
		AcCoreTest::WriteMovementDat(DarkDestinyPath, {{0x02002240u, DarkDestinySetup}});
		assert(AcCore::IsDarkDestinyPortalDat(DarkDestinyPath));
		assert(!AcCore::IsDarkDestinyPortalDat(DatDirectory / "missing.dat"));
	}

	// No overlay: nothing is reported, as before patching existed.
	assert(InterrogationRoundTrip().empty());

	const std::string ServerKey = MakeDatOverlayServerKey("Play.Example.com", 9000);
	assert(ServerKey == "play.example.com_9000");
	assert(MakeDatOverlayServerKey("..", 1) == "server.._1");
	assert(ActivateDatOverlay(OverlayRoot, ServerKey, DatDirectory) && IsDatOverlayActive());
	{
		std::ifstream Marker(OverlayRoot / DatOverlayLastServerFileName);
		std::string Line;
		std::getline(Marker, Line);
		assert(Line == ServerKey);
	}
	assert(HasSpans(InterrogationRoundTrip(), {{1, 5}}));
	assert(GetEffectiveDatIteration(EDatOverlayFile::Portal) == 5u && GetEffectiveDatIteration(EDatOverlayFile::Cell) == 0u);
	const uint64_t ActivatedGeneration = GetDatOverlayGeneration(EDatOverlayFile::Portal);

	{
		FDddData Malformed;
		std::vector<uint8_t> Bytes = DataMessage(0x06000001u, 6, false, {7});
		Bytes[24] = 2; // the compressed flag is 0 or 1
		assert(!DecodeDddData(Bytes.data(), Bytes.size(), Malformed) && Malformed.Contents.empty());
		Bytes = DataMessage(0x06000001u, 6, false, {7, 7});
		Bytes.pop_back();
		assert(!DecodeDddData(Bytes.data(), Bytes.size(), Malformed));
	}

	// Iteration 6 replaces one record, adds one (compressed) and purges one; iteration 7 changes nothing.
	FDddPatchTracker Tracker;
	FDatContainer Before;
	assert(Before.Open(PortalPath));
	Tracker.Receive(Decode(DataMessage(0x06000001u, 6, false, {7, 7, 7})));
	assert(!Tracker.HasBegun() && !Tracker.IsComplete());
	FDddBegin Begin;
	Begin.ExpectedDataBytes = 64;
	Begin.MissingIterations.push_back({PortalStamp, 6, {0x06000001u, 0x06000004u}, {0x06000003u}});
	Begin.MissingIterations.push_back({PortalStamp, 7, {}, {}});
	Tracker.Begin(Begin);
	assert(!Tracker.IsComplete() && Tracker.GetPendingCount() == 1);
	assert(HasSpans(InterrogationRoundTrip(), {{1, 5}, {7, 1}}));

	// u32 uncompressed size, then a stored zlib block of "abc" and its Adler-32.
	const std::vector<uint8_t> Compressed{3, 0, 0, 0, 0x78, 0x01, 0x01, 3, 0, 0xFC, 0xFF, 'a', 'b', 'c', 0x02, 0x4D, 0x01, 0x27};
	const FDddData Last = Decode(DataMessage(0x06000004u, 6, true, Compressed));
	assert(Last.DatFileStamp == PortalStamp && Last.DataType == 6u && Last.DataId == 0x06000004u && Last.Iteration == 6u &&
		Last.bCompressed && Last.PackVersion == 3u && Last.Contents == Compressed);
	Tracker.Receive(Last);
	assert(Tracker.IsComplete() && Tracker.GetPendingCount() == 0 && Tracker.GetReceivedCount() == 2);
	{
		std::vector<uint8_t> Bytes;
		assert(ReadDatOverlayRecord(EDatOverlayFile::Portal, 0x06000004u, Bytes, 32) == AcCore::EDatOverlayRecord::Available);
		assert((Bytes == std::vector<uint8_t>{'a', 'b', 'c'}));
		assert(ReadDatOverlayRecord(EDatOverlayFile::Portal, 0x06000004u, Bytes, 2) == AcCore::EDatOverlayRecord::Invalid && Bytes.empty());
		assert(ReadDatOverlayRecord(EDatOverlayFile::Portal, 0x06000003u, Bytes, 32) == AcCore::EDatOverlayRecord::Purged);
		assert(ReadDatOverlayRecord(EDatOverlayFile::Portal, 0x06000002u, Bytes, 32) == AcCore::EDatOverlayRecord::Absent);
	}

	const auto CheckPatched = [&PortalPath]()
	{
		FDatContainer Dat;
		std::vector<uint8_t> Bytes;
		assert(Dat.Open(PortalPath));
		assert(Dat.ReadBytes(0x06000001u, Bytes) && (Bytes == std::vector<uint8_t>{7, 7, 7}));
		assert(Dat.FindEntry(0x06000001u)->bInOverlay && Dat.FindEntry(0x06000001u)->Iteration == 6u);
		assert(Dat.ReadBytes(0x06000004u, Bytes) && (Bytes == std::vector<uint8_t>{'a', 'b', 'c'}));
		assert(!Dat.ReadBytes(0x06000004u, Bytes, 2) && Bytes.empty());
		assert(Dat.ReadBytes(0x06000002u, Bytes) && (Bytes == std::vector<uint8_t>{4, 5}) && !Dat.FindEntry(0x06000002u)->bInOverlay);
		assert(!Dat.FindEntry(0x06000003u) && !Dat.ReadBytes(0x06000003u, Bytes));
		assert((Dat.GetIds() == std::vector<uint32_t>{0x06000001u, 0x06000002u, 0x06000004u, DatIterationRecordId}));
		FDatContainer Installed;
		assert(Installed.OpenInstalled(PortalPath) && Installed.ReadBytes(0x06000001u, Bytes) &&
			(Bytes == std::vector<uint8_t>{1, 2, 3}) && Installed.FindEntry(0x06000003u));
	};
	CheckPatched();
	{
		// Containers of one file share its index; the server's records stay each container's own (#9608).
		FDatContainer Patched;
		FDatContainer Installed;
		assert(Patched.Open(PortalPath) && Installed.OpenInstalled(PortalPath));
		assert(Patched.FindEntry(0x06000002u) == Before.FindEntry(0x06000002u) &&
			Installed.FindEntry(0x06000002u) == Before.FindEntry(0x06000002u));
		assert(Patched.FindEntry(0x06000001u) != Before.FindEntry(0x06000001u));
	}
	// A container opened before the records arrived keeps what it read; the player's DAT is never written.
	{
		std::vector<uint8_t> Bytes;
		assert(Before.ReadBytes(0x06000001u, Bytes) && (Bytes == std::vector<uint8_t>{1, 2, 3}) && Before.FindEntry(0x06000003u));
		assert(ReadAll(PortalPath) == InstalledBytes);
	}

	assert(HasSpans(InterrogationRoundTrip(), {{1, 7}}));
	assert(ApplyDatOverlayIteration(EDatOverlayFile::Portal, 9));
	assert(HasSpans(InterrogationRoundTrip(), {{1, 7}, {9, 1}}) && GetEffectiveDatIteration(EDatOverlayFile::Portal) == 9u);
	{
		const FDatOverlayChanges Changes = CollectDatOverlayChanges(EDatOverlayFile::Portal, ActivatedGeneration);
		assert(!Changes.bReset && Changes.Generation == GetDatOverlayGeneration(EDatOverlayFile::Portal) &&
			Changes.Generation > ActivatedGeneration);
		assert((Changes.Ids == std::vector<uint32_t>{0x06000001u, 0x06000003u, 0x06000004u}));
		assert(CollectDatOverlayChanges(EDatOverlayFile::Portal, Changes.Generation).Ids.empty());
		assert(CollectDatOverlayChanges(EDatOverlayFile::Portal, ActivatedGeneration - 1).bReset);
	}

	// A crash mid-record leaves a torn tail: the next activation cuts it off and keeps every whole record.
	const std::filesystem::path OverlayPath = OverlayRoot / ServerKey / "client_portal.ovl";
	DeactivateDatOverlay();
	assert(!IsDatOverlayActive() && InterrogationRoundTrip().empty());
	assert(ActivateDatOverlay(OverlayRoot, ServerKey, DatDirectory, "second-base"));
	assert(AcCore::GetActiveDatOverlayDirectory() == OverlayRoot / ServerKey / "dat-sources" / "second-base");
	assert(HasSpans(InterrogationRoundTrip(), {{1, 5}}));
	DeactivateDatOverlay();
	{
		FDatContainer Dat;
		std::vector<uint8_t> Bytes;
		assert(Dat.Open(PortalPath) && Dat.ReadBytes(0x06000001u, Bytes) && (Bytes == std::vector<uint8_t>{1, 2, 3}));
	}
	const uintmax_t WholeLength = std::filesystem::file_size(OverlayPath);
	{
		std::ofstream Torn(OverlayPath, std::ios::binary | std::ios::app);
		const uint8_t Partial[] = {1, 0x05, 0, 0, 0x06, 6, 0, 0, 0, 0, 100, 0, 0, 0, 1, 2, 3};
		Torn.write(reinterpret_cast<const char*>(Partial), sizeof(Partial));
	}
	assert(std::filesystem::file_size(OverlayPath) > WholeLength);
	assert(ActivateDatOverlay(OverlayRoot, ServerKey, DatDirectory));
	assert(std::filesystem::file_size(OverlayPath) == WholeLength);
	assert(CollectDatOverlayChanges(EDatOverlayFile::Portal, ActivatedGeneration).bReset);
	CheckPatched();
	assert(HasSpans(InterrogationRoundTrip(), {{1, 7}, {9, 1}}));
	assert(StoreDatOverlayRecord(EDatOverlayFile::Portal, 0x06000005u, 10, false, IterationRecord.data(), 4));
	{
		FDatContainer Dat;
		std::vector<uint8_t> Bytes;
		assert(Dat.Open(PortalPath) && Dat.ReadBytes(0x06000005u, Bytes) && (Bytes == std::vector<uint8_t>{5, 0, 0, 0}));
	}

#if defined(_WIN32)
	// #9060: an overlay an administrator run left unwritable to this account keeps its patches and takes new ones,
	// instead of turning server DAT patches off for good.
	{
		DeactivateDatOverlay();
		const std::string Path = OverlayPath.string();
		const std::string Deny = "icacls \"" + Path + "\" /deny " + CurrentAccountForIcacls() + ":(WD,AD,WEA,WA) >nul";
		assert(std::system(Deny.c_str()) == 0);
		{
			std::ofstream Probe(OverlayPath, std::ios::binary | std::ios::app);
			assert(!Probe);
		}
		const bool bActivated = ActivateDatOverlay(OverlayRoot, ServerKey, DatDirectory);
		std::system(("icacls \"" + Path + "\" /reset >nul 2>nul").c_str());
		assert(bActivated && IsDatOverlayActive());
		FDatContainer Dat;
		std::vector<uint8_t> Bytes;
		assert(Dat.Open(PortalPath) && Dat.ReadBytes(0x06000001u, Bytes) && (Bytes == std::vector<uint8_t>{7, 7, 7}));
		assert(Dat.Open(PortalPath) && Dat.ReadBytes(0x06000005u, Bytes) && (Bytes == std::vector<uint8_t>{5, 0, 0, 0}));
		assert(StoreDatOverlayRecord(EDatOverlayFile::Portal, 0x06000009u, 10, false, IterationRecord.data(), 4));
		assert(ActivateDatOverlay(OverlayRoot, ServerKey, DatDirectory));
		FDatContainer Reopened;
		assert(Reopened.Open(PortalPath) && Reopened.ReadBytes(0x06000009u, Bytes) && (Bytes == std::vector<uint8_t>{5, 0, 0, 0}));
	}
#endif

	// A record satisfies the pending iterations up to its own: an older copy leaves a later iteration waiting, and
	// one sent at its newest iteration (as ACE sends a record several iterations list) satisfies them all.
	{
		FDddPatchTracker Iterations;
		FDddBegin Offer;
		Offer.MissingIterations.push_back({PortalStamp, 10, {0x06000006u}, {}});
		Offer.MissingIterations.push_back({PortalStamp, 11, {0x06000006u}, {}});
		Offer.MissingIterations.push_back({PortalStamp, 12, {0x06000007u}, {}});
		Offer.MissingIterations.push_back({PortalStamp, 13, {0x06000007u}, {}});
		Iterations.Begin(Offer);
		assert(Iterations.GetPendingCount() == 4);
		assert(Iterations.Receive(Decode(DataMessage(0x06000006u, 10, false, {10}))));
		assert(!Iterations.IsComplete() && Iterations.GetPendingCount() == 3);
		assert(!Iterations.Receive(Decode(DataMessage(0x06000006u, 10, false, {10}))) && Iterations.GetPendingCount() == 3);
		assert(Iterations.Receive(Decode(DataMessage(0x06000007u, 13, false, {13}))) && Iterations.GetPendingCount() == 1);
		assert(Iterations.Receive(Decode(DataMessage(0x06000006u, 11, false, {11}))) && Iterations.IsComplete());
		assert(!Iterations.HasFailed() && GetEffectiveDatIteration(EDatOverlayFile::Portal) == 13u);
	}

	// A record that arrives before BeginDDD is the offer's download: a purge the same offer lists does not drop it.
	{
		FDddPatchTracker Early;
		assert(Early.Receive(Decode(DataMessage(0x06000008u, 14, false, {14}))));
		assert(!Early.Receive(Decode(DataMessage(0x06000008u, 14, false, {14}))));
		FDddBegin Offer;
		Offer.MissingIterations.push_back({PortalStamp, 14, {0x06000008u}, {0x06000008u}});
		Early.Begin(Offer);
		assert(Early.IsComplete());
		FDatContainer Dat;
		std::vector<uint8_t> Bytes;
		assert(Dat.Open(PortalPath) && Dat.ReadBytes(0x06000008u, Bytes) && (Bytes == std::vector<uint8_t>{14}));
	}

	// Another server's overlay starts from the installed DATs.
	assert(ActivateDatOverlay(OverlayRoot, MakeDatOverlayServerKey("127.0.0.1", 9000), DatDirectory));
	{
		// A server's patch can bring Dark Destiny's scenery to other DATs; the installed file alone does not have it.
		std::vector<uint8_t> PatchedSetup;
		AppendWords(PatchedSetup, {0x02002240u, 4u, 1u, 0x01005AE3u});
		assert(StoreDatOverlayRecord(EDatOverlayFile::Portal, 0x02002240u, 10, false, PatchedSetup.data(),
			PatchedSetup.size()));
		assert(AcCore::IsDarkDestinyPortalDat(PortalPath, true));
		assert(!AcCore::IsDarkDestinyPortalDat(PortalPath));
	}
	assert(HasSpans(InterrogationRoundTrip(), {{1, 5}}));
	{
		FDatContainer Dat;
		std::vector<uint8_t> Bytes;
		assert(Dat.Open(PortalPath) && Dat.ReadBytes(0x06000001u, Bytes) && (Bytes == std::vector<uint8_t>{1, 2, 3}));
	}
	DeactivateDatOverlay();

	// A record the overlay cannot keep fails the patch rather than completing it.
	{
		FDddPatchTracker Unkept;
		FDddBegin Offer;
		Offer.MissingIterations.push_back({PortalStamp, 6, {0x06000001u}, {}});
		Unkept.Begin(Offer);
		assert(!Unkept.Receive(Decode(DataMessage(0x06000001u, 6, false, {6}))));
		assert(Unkept.HasFailed() && !Unkept.IsComplete());
	}

	std::error_code Error;
	std::filesystem::remove_all(Root, Error);
	std::puts("dat_overlay_test passed");
	return 0;
}

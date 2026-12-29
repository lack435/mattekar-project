// A server's published DAT records (AcServerRecords.h, #10013): reading the manifest, and laying a set into the
// server's overlay so that a broken or interrupted download never leaves half of one.
#undef NDEBUG
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcServerRecords.h"
#include "DatTestFile.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

using AcCore::ActivateDatOverlay;
using AcCore::ComputeSha256;
using AcCore::DatIterationRecordId;
using AcCore::DeactivateDatOverlay;
using AcCore::DecodeServerManifest;
using AcCore::EDatOverlayFile;
using AcCore::EServerRecordDat;
using AcCore::FDatContainer;
using AcCore::FInstalledServerRecords;
using AcCore::FServerManifest;
using AcCore::FServerRecordInstall;
using AcCore::FSha256Digest;
using AcCore::ReadInstalledServerRecords;
using FBytes = std::vector<uint8_t>;
using EReceive = FServerRecordInstall::EReceive;

static std::string Hex(const FSha256Digest& Digest)
{
	std::string Text;
	for (const uint8_t Byte : Digest)
	{
		char Pair[3] = {};
		std::snprintf(Pair, sizeof(Pair), "%02x", Byte);
		Text += Pair;
	}
	return Text;
}

static FSha256Digest HashText(const std::string& Text)
{
	return ComputeSha256(reinterpret_cast<const uint8_t*>(Text.data()), Text.size());
}

/** What a server publishes: lines in order, and the served bytes of each record. */
class FServer
{
public:
	void Line(const std::string& Text) { Lines += Text + "\n"; }

	void Record(uint32_t Id, uint32_t Iteration, const FBytes& Data, uint16_t Version = 1)
	{
		FBytes Served = {0, 0, static_cast<uint8_t>(Version), static_cast<uint8_t>(Version >> 8u)};
		for (unsigned Shift = 0; Shift < 32; Shift += 8)
		{
			Served.push_back(static_cast<uint8_t>(Iteration >> Shift));
		}
		Served.insert(Served.end(), Data.begin(), Data.end());
		char Text[160] = {};
		std::snprintf(Text, sizeof(Text), "%08X %u %u %u ", Id, static_cast<unsigned>(Version), Iteration,
			static_cast<unsigned>(Data.size()));
		Line(Text + Hex(ComputeSha256(Served.data(), Served.size())));
		All.insert(All.end(), Served.begin(), Served.end());
		Records.push_back(Served);
	}

	std::string Text() const { return "AC-OVERLAY 1\n" + Lines + "END " + std::to_string(Records.size()) + "\n"; }

	FServerManifest Manifest() const
	{
		FServerManifest Out;
		std::string Error;
		const std::string Whole = Text();
		const bool bRead = DecodeServerManifest(reinterpret_cast<const uint8_t*>(Whole.data()), Whole.size(), Out, Error);
		if (!bRead)
		{
			std::printf("%s\n", Error.c_str());
		}
		assert(bRead && Out.Records.size() == Records.size());
		return Out;
	}

	std::string Lines;
	FBytes All;
	std::vector<FBytes> Records;
};

static bool Reads(const std::string& Text)
{
	FServerManifest Manifest;
	std::string Error;
	const bool bRead = DecodeServerManifest(reinterpret_cast<const uint8_t*>(Text.data()), Text.size(), Manifest, Error);
	assert(bRead == Error.empty() && (bRead || Manifest.Records.empty()));
	return bRead;
}

static void CheckSha256()
{
	assert(Hex(HashText("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	assert(Hex(HashText("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	const std::string Million(1000000, 'a');
	assert(Hex(HashText(Million)) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
	// Pieces of any size give the same digest, across every padding length.
	for (size_t Size = 0; Size < 200; ++Size)
	{
		AcCore::FSha256 Pieces;
		for (size_t Start = 0; Start < Size; Start += 7)
		{
			Pieces.Update(reinterpret_cast<const uint8_t*>(Million.data()) + Start, std::min<size_t>(7, Size - Start));
		}
		assert(Pieces.Finish() == HashText(Million.substr(0, Size)));
	}
}

static void CheckManifest()
{
	FServer Server;
	Server.Line("PATCH 9 100 00 00");
	Server.Line("WORLD Test World");
	Server.Line("SOMETHING new 1 2");
	Server.Line("BASE portal 2072 1 00");
	Server.Line("RELEASE 2101-1203-994 28.12");
	Server.Line("DEL 04200000 FFFF0000");
	Server.Record(0x01000001u, 2073, {1, 2, 3}, 7);
	Server.Line("DAT cell");
	Server.Line("DEL 01000100");
	Server.Line("DEL FFFF0001");
	Server.Line("DEL 0000FFFF 0000FFFF");
	Server.Record(0x01000200u, 983, {4});
	Server.Line("DAT highres");
	Server.Line("DEL 06000001");
	Server.Record(0x06000001u, 1, {5, 6});
	Server.Line("ALL " + std::to_string(Server.All.size()) + " " + Hex(ComputeSha256(Server.All.data(), Server.All.size())));
	const FServerManifest Manifest = Server.Manifest();
	assert(Manifest.Digest == HashText(Server.Text()) && Manifest.WorldName == "Test World");
	assert((Manifest.ReleaseIterations == std::array<uint32_t, 3>{2101, 1203, 994}));
	assert(Manifest.Records[0].Id == 0x01000001u && Manifest.Records[0].Version == 7 && Manifest.Records[0].Iteration == 2073 &&
		Manifest.Records[0].Size == 3 && Manifest.Records[0].Dat == EServerRecordDat::Unstated);
	assert(Manifest.Records[1].Dat == EServerRecordDat::Cell && Manifest.Records[1].BundleOffset == 11);
	assert(Manifest.Records[2].Dat == EServerRecordDat::Unused && Manifest.Records[2].BundleOffset == 20);
	assert(Manifest.bHasBundle && Manifest.BundleSize == 30);
	assert(Manifest.Deletions.size() == 2 && Manifest.Deletions[0].Mask == 0xFFFF0000u &&
		Manifest.Deletions[1].Mask == 0xFFFFFFFFu && Manifest.Deletions[1].Dat == EServerRecordDat::Cell);

	// Cut off anywhere it is refused as a whole, never read as a smaller set.
	const std::string Whole = Server.Text();
	for (size_t Size = 0; Size < Whole.size(); ++Size)
	{
		assert(!Reads(Whole.substr(0, Size)));
	}
	assert(!Reads(Whole + "\n") && !Reads(Whole + "DEL 01000001\n"));

	const std::string Digest(64, 'a');
	const auto Body = [](const std::string& Lines) { return "AC-OVERLAY 1\n" + Lines; };
	assert(Reads(Body("END 0\n")) && Reads("AC-OVERLAY 1\r\n01000001 1 5 4 " + Digest + "\r\nEND 1\r\n"));
	assert(!Reads("AC-OVERLAY 2\nEND 0\n"));
	assert(!Reads(Body("01000001 1 5 4 " + Digest + "\nEND 2\n")));
	assert(!Reads(Body("01000001 1 5 4 " + Digest + "\n01000001 1 5 4 " + Digest + "\nEND 2\n")));
	for (const char* Line : {"01000001 1 5 4", "01000001 1 5 0 ", "01000001 1 5 8388609 ", "01000001 1 5 99999999999999999999 ",
		"01000001 65536 5 4 ", "01000001 1 4000000000 4 ", "01000001 1 -5 4 ", "01000001 1 5 4 a"})
	{
		assert(!Reads(Body(std::string(Line) + Digest + "\nEND 1\n")));
	}
	assert(!Reads(Body("DEL 0100\nEND 0\n")) && !Reads(Body("DEL 01000001 xyz\nEND 0\n")));
	const auto Masks = [&Body](unsigned Count)
	{
		std::string Lines;
		for (unsigned Index = 0; Index < Count; ++Index)
		{
			char Line[32] = {};
			std::snprintf(Line, sizeof(Line), "DEL 01000001 %08X\n", 0xFFFFFF00u + Index);
			Lines += Line;
		}
		return Body(Lines + "END 0\n");
	};
	assert(Reads(Masks(64)) && !Reads(Masks(65)));
	{
		// Only the first 16,384 deletion lines do anything, those that name reserved ids included.
		FServer Many;
		for (size_t Index = 1; Index < AcCore::MaximumServerDeletions; ++Index)
		{
			Many.Line("DEL FFFF0001");
		}
		Many.Line("DEL 01000001");
		Many.Line("DEL 01000002");
		Many.Line("DEL nonsense");
		const FServerManifest Read = Many.Manifest();
		assert(Read.Deletions.size() == 1 && Read.Deletions[0].Id == 0x01000001u);
	}
	// Records that together pass the limit: 65 of the largest.
	std::string Large;
	for (unsigned Index = 0; Index < 65; ++Index)
	{
		char Id[9] = {};
		std::snprintf(Id, sizeof(Id), "%08X", 0x01000001u + Index);
		Large += std::string(Id) + " 1 5 8388608 " + Digest + "\n";
	}
	assert(!Reads(Body(Large + "END 65\n")));
	assert(!Reads(std::string(AcCore::MaximumServerManifestBytes + 1, 'a')));
	// A bundle that is not the records' own length is not offered.
	FServer Wrong;
	Wrong.Record(0x01000001u, 5, {1});
	Wrong.Line("ALL 10 " + Digest);
	assert(!Wrong.Manifest().bHasBundle);
}

namespace
{
	struct FWorld
	{
		std::filesystem::path Root;
		std::filesystem::path Dats;
		std::filesystem::path Overlay;
		std::string Key;

		std::map<uint32_t, FBytes> Read(EDatOverlayFile File) const
		{
			const std::filesystem::path Path = Dats / AcCore::GetDatOverlayDatName(File);
			assert(ActivateDatOverlay(Root / "dat-overlay", Key, Dats, "base"));
			assert(AcCore::GetActiveDatOverlayDirectory() == Overlay);
			std::map<uint32_t, FBytes> Contents;
			{
				FDatContainer Dat;
				assert(Dat.Open(Path));
				for (const uint32_t Id : Dat.GetIds())
				{
					if (Id < 0xFFFF0000u)
					{
						assert(Dat.ReadBytes(Id, Contents[Id]));
					}
				}
			}
			DeactivateDatOverlay();
			return Contents;
		}

		std::vector<uint32_t> Iterations() const
		{
			assert(ActivateDatOverlay(Root / "dat-overlay", Key, Dats, "base"));
			std::vector<uint32_t> Highest;
			for (const EDatOverlayFile File : {EDatOverlayFile::Portal, EDatOverlayFile::Cell, EDatOverlayFile::Language})
			{
				assert(AcCore::GetEffectiveDatIterations(File).size() == 1);
				Highest.push_back(AcCore::GetEffectiveDatIteration(File));
			}
			DeactivateDatOverlay();
			return Highest;
		}
	};
}

static FBytes IterationSet(uint32_t Count)
{
	FBytes Bytes(12);
	AcCoreTest::PutWord(Bytes, 0, Count);
	AcCoreTest::PutWord(Bytes, 4, 0u - Count);
	AcCoreTest::PutWord(Bytes, 8, 1u);
	return Bytes;
}

static FWorld MakeWorld(const std::filesystem::path& Root)
{
	FWorld World;
	World.Root = Root;
	World.Dats = Root / "dat";
	World.Key = "test_9000";
	World.Overlay = Root / "dat-overlay" / World.Key / "dat-sources" / "base";
	std::filesystem::create_directories(World.Dats);
	AcCoreTest::WriteMovementDat(World.Dats / "client_portal.dat", {
		{0x01000100u, {1}}, {0x01000101u, {2}}, {0x06000001u, {3}}, {DatIterationRecordId, IterationSet(5)}});
	AcCoreTest::WriteMovementDat(World.Dats / "client_cell_1.dat", {
		{0x0100FFFFu, {10}}, {0x0420FFFFu, {11}}, {0x0420FFFEu, {12}}, {0x04200100u, {13}}, {0x04200101u, {14}},
		{0x01000100u, {15}}, {DatIterationRecordId, IterationSet(3)}});
	AcCoreTest::WriteMovementDat(World.Dats / "client_local_English.dat", {
		{0x21000001u, {20}}, {DatIterationRecordId, IterationSet(2)}});
	return World;
}

static void Fetch(FServerRecordInstall& Install, const FServer& Server)
{
	for (const size_t Index : Install.GetMissing())
	{
		assert(Install.Receive(Index, Server.Records[Index].data(), Server.Records[Index].size()) == EReceive::Kept);
	}
	assert(Install.GetMissing().empty());
}

static size_t InstallAll(const FWorld& World, const FServer& Server)
{
	FServerRecordInstall Install;
	std::string Error;
	assert(Install.Begin(Server.Manifest(), World.Overlay, World.Dats, Error));
	const size_t Fetched = Install.GetMissing().size();
	Fetch(Install, Server);
	const bool bFinished = Install.Finish(Error);
	if (!bFinished)
	{
		std::printf("%s\n", Error.c_str());
	}
	assert(bFinished);
	return Fetched;
}

static bool Holds(const FWorld& World, const FServer& Server)
{
	FInstalledServerRecords Installed;
	return ReadInstalledServerRecords(World.Overlay, Installed) && Installed.InstalledAt > 0 &&
		Installed.ManifestDigest == Server.Manifest().Digest;
}

static void CheckInstall(const std::filesystem::path& Root)
{
	const FWorld World = MakeWorld(Root);
	FInstalledServerRecords Installed;
	assert(!ReadInstalledServerRecords(World.Overlay, Installed));

	FServer First;
	First.Record(0x01000100u, 6, {100});       // both DATs know this id: the portal's model
	First.Record(0x01000102u, 7, FBytes(70000, 101)); // a new model
	First.Record(0x04200102u, 5, {102});       // a new room: a portal type, but in a block with rooms
	First.Record(0x0507FFFEu, 4, {103});       // a block that has rooms only with this set
	First.Record(0x05070100u, 4, {104});
	First.Record(0x06000002u, 6, {105});
	First.Record(0x21000002u, 3, {106});
	First.Record(0xB3AD0100u, 4, {107});

	// The download breaks off, sends something else, and goes on after a restart.
	std::string Error;
	{
		FServerRecordInstall Install;
		assert(Install.Begin(First.Manifest(), World.Overlay, World.Dats, Error) && Install.GetMissing().size() == 8);
		FBytes Bad = First.Records[1];
		Bad.back() ^= 1;
		assert(Install.Receive(1, Bad.data(), Bad.size()) == EReceive::Mismatch);
		assert(Install.Receive(1, First.Records[1].data(), First.Records[1].size() - 1) == EReceive::Mismatch);
		assert(Install.Receive(1, First.Records[0].data(), First.Records[0].size()) == EReceive::Mismatch);
		assert(Install.Receive(1, First.Records[1].data(), First.Records[1].size()) == EReceive::Kept);
		assert(Install.Receive(3, First.Records[3].data(), First.Records[3].size()) == EReceive::Kept);
		assert(!Install.Finish(Error) && !Error.empty() && !Holds(World, First));
	}
	assert(World.Read(EDatOverlayFile::Portal).size() == 3);
	{
		// The game stopped while it wrote a record: that one is fetched again, the whole ones are not.
		std::ofstream Torn(World.Overlay / "server-records.download", std::ios::binary | std::ios::app);
		Torn.write("\1\0\0\0\0\1\0\0\0\0\7\0", 12);
	}
	assert(InstallAll(World, First) == 6 && Holds(World, First));
	assert(!std::filesystem::exists(World.Overlay / "server-records.download"));

	const std::map<uint32_t, FBytes> FirstPortal = World.Read(EDatOverlayFile::Portal);
	const std::map<uint32_t, FBytes> FirstCell = World.Read(EDatOverlayFile::Cell);
	assert((FirstPortal == std::map<uint32_t, FBytes>{{0x01000100u, {100}}, {0x01000101u, {2}},
		{0x01000102u, FBytes(70000, 101)}, {0x06000001u, {3}}, {0x06000002u, {105}}}));
	assert((FirstCell == std::map<uint32_t, FBytes>{{0x0100FFFFu, {10}}, {0x0420FFFFu, {11}}, {0x0420FFFEu, {12}},
		{0x04200100u, {13}}, {0x04200101u, {14}}, {0x04200102u, {102}}, {0x01000100u, {15}}, {0x0507FFFEu, {103}},
		{0x05070100u, {104}}, {0xB3AD0100u, {107}}}));
	assert(World.Read(EDatOverlayFile::Language).at(0x21000002u) == FBytes{106});
	assert((World.Iterations() == std::vector<uint32_t>{7, 5, 3}));

	// The same manifest again fetches nothing and leaves the files alone.
	const auto PortalSize = [&World]() { return std::filesystem::file_size(World.Overlay / "client_portal.ovl"); };
	const uintmax_t Before = PortalSize();
	assert(InstallAll(World, First) == 0 && PortalSize() == Before && Holds(World, First));

	// The next version changes one record, withdraws a replaced, a new and a room record, and deletes a landblock's
	// records but gives one of them back.
	FServer Second;
	Second.Line("RELEASE 9-6-3");
	Second.Line("DEL 04200000 FFFF0000");
	Second.Record(0x01000102u, 8, {110});
	Second.Record(0x0420FFFFu, 6, {111});
	Second.Record(0x0507FFFEu, 4, {103});
	Second.Record(0x05070100u, 4, {104});
	Second.Record(0x21000002u, 3, {106});
	{
		// Until the last record is there, the first set stays the complete one.
		FServerRecordInstall Install;
		assert(Install.Begin(Second.Manifest(), World.Overlay, World.Dats, Error));
		assert((Install.GetMissing() == std::vector<size_t>{0, 1}));
		assert(Install.Receive(0, Second.Records[0].data(), Second.Records[0].size()) == EReceive::Kept);
	}
	assert(Holds(World, First) && World.Read(EDatOverlayFile::Portal) == FirstPortal);

	{
		// The manifest changed again before the download was complete: what is left of it goes, so the file cannot grow.
		const std::filesystem::path Download = World.Overlay / "server-records.download";
		const uintmax_t Old = std::filesystem::file_size(Download);
		FServer Third;
		Third.Line("RELEASE 9-6-3");
		Third.Record(0x01000102u, 9, {130});
		FServerRecordInstall Install;
		assert(Install.Begin(Third.Manifest(), World.Overlay, World.Dats, Error) && Install.GetMissing().size() == 1);
		assert(std::filesystem::file_size(Download) < Old);
		assert(Install.Begin(Second.Manifest(), World.Overlay, World.Dats, Error) && Install.GetMissing().size() == 2);
		assert(Install.Receive(0, Second.Records[0].data(), Second.Records[0].size()) == EReceive::Kept);
	}

	// A crash while the set was being laid in: the second version's records are there, the set file still says it is
	// installing. The first set counts again, byte for byte.
	const std::filesystem::path Saved = Root / "saved";
	std::filesystem::copy(World.Overlay, Saved, std::filesystem::copy_options::recursive);
	assert(InstallAll(World, Second) == 1 && Holds(World, Second));
	{
		std::ifstream SetFile(Saved / "server-records", std::ios::binary);
		std::string Text((std::istreambuf_iterator<char>(SetFile)), std::istreambuf_iterator<char>());
		assert(Text.find(Hex(First.Manifest().Digest)) != std::string::npos);
		Text.replace(Text.find("complete"), 8, "installing");
		const std::filesystem::path Crashed = Root / "crashed";
		std::filesystem::copy(World.Overlay, Crashed, std::filesystem::copy_options::recursive);
		std::ofstream(Crashed / "server-records", std::ios::binary | std::ios::trunc) << Text;
		assert(ReadInstalledServerRecords(Crashed, Installed) && Installed.ManifestDigest == First.Manifest().Digest);
		for (const char* Name : {"client_portal.ovl", "client_cell_1.ovl", "client_local_English.ovl"})
		{
			assert(std::filesystem::file_size(Crashed / Name) == std::filesystem::file_size(Saved / Name));
		}
		// And it stays so.
		assert(ReadInstalledServerRecords(Crashed, Installed) && Installed.ManifestDigest == First.Manifest().Digest);

		// The same without a set before it: none is complete, and what the install appended is gone.
		Text.replace(Text.find(Hex(First.Manifest().Digest)), 64, std::string(64, '0'));
		std::ofstream(Crashed / "server-records", std::ios::binary | std::ios::trunc) << Text;
		std::ofstream(Crashed / "client_portal.ovl", std::ios::binary | std::ios::app) << "half a record";
		assert(!ReadInstalledServerRecords(Crashed, Installed) && !std::filesystem::exists(Crashed / "server-records"));
		assert(std::filesystem::file_size(Crashed / "client_portal.ovl") == std::filesystem::file_size(Saved / "client_portal.ovl"));
	}
	assert((World.Read(EDatOverlayFile::Portal) == std::map<uint32_t, FBytes>{{0x01000100u, {1}}, {0x01000101u, {2}},
		{0x01000102u, {110}}, {0x06000001u, {3}}}));
	assert((World.Read(EDatOverlayFile::Cell) == std::map<uint32_t, FBytes>{{0x0100FFFFu, {10}}, {0x0420FFFFu, {111}},
		{0x01000100u, {15}}, {0x0507FFFEu, {103}}, {0x05070100u, {104}}}));
	assert((World.Iterations() == std::vector<uint32_t>{9, 6, 3}));

	// Records the server's login sends later stay on top; the set still counts as complete.
	assert(ActivateDatOverlay(Root / "dat-overlay", World.Key, World.Dats, "base"));
	const uint8_t Live = 120;
	assert(AcCore::StoreDatOverlayRecord(EDatOverlayFile::Cell, 0x99990100u, 1, false, &Live, 1));
	{
		// While a session has the overlay open nothing may install into it.
		FServerRecordInstall Install;
		assert(!Install.Begin(First.Manifest(), World.Overlay, World.Dats, Error) && !Error.empty());
	}
	DeactivateDatOverlay();
	assert(Holds(World, Second) && World.Read(EDatOverlayFile::Cell).count(0x99990100u));

	// Back to the first version: what the second deleted is retail's again, the live record is gone. The DATs whose
	// iteration goes back start over, as a server refuses a client that reports a newer one than its own.
	assert(InstallAll(World, First) == 7 && Holds(World, First));
	assert((World.Iterations() == std::vector<uint32_t>{7, 5, 3}));
	assert(World.Read(EDatOverlayFile::Portal) == FirstPortal && World.Read(EDatOverlayFile::Cell) == FirstCell);

	// A power cut left the set file empty while the second version was half in: no set is complete, and the next
	// install puts everything right.
	const std::filesystem::path FirstFiles = Root / "first";
	std::filesystem::copy(World.Overlay, FirstFiles, std::filesystem::copy_options::recursive);
	InstallAll(World, Second);
	for (const char* Name : {"client_cell_1.ovl", "client_local_English.ovl"})
	{
		std::filesystem::copy_file(FirstFiles / Name, World.Overlay / Name, std::filesystem::copy_options::overwrite_existing);
	}
	std::ofstream(World.Overlay / "server-records", std::ios::binary | std::ios::trunc).close();
	assert(!Holds(World, First) && !Holds(World, Second));
	InstallAll(World, First);
	assert(Holds(World, First) && World.Read(EDatOverlayFile::Portal) == FirstPortal && World.Read(EDatOverlayFile::Cell) == FirstCell);

	// An overlay file that lost its end is no complete set, and only what is gone is fetched.
	std::filesystem::resize_file(World.Overlay / "client_portal.ovl", 8);
	assert(!Holds(World, First));
	assert(InstallAll(World, First) == 3 && Holds(World, First) && World.Read(EDatOverlayFile::Portal) == FirstPortal);

	// A server can publish other content under the numbers it had: one record changed to another of its length, one new,
	// one room gone. Only the manifest's hash tells, and it is enough.
	FServer Same;
	Same.Record(0x01000100u, 6, {200});
	Same.Record(0x01000102u, 7, FBytes(70000, 101));
	Same.Record(0x01000103u, 7, {201});
	Same.Record(0x04200102u, 5, {102});
	Same.Record(0x0507FFFEu, 4, {103});
	Same.Record(0x06000002u, 6, {105});
	Same.Record(0x21000002u, 3, {106});
	Same.Record(0xB3AD0100u, 4, {107});
	assert(!Holds(World, Same));
	assert(InstallAll(World, Same) == 2 && Holds(World, Same) && !Holds(World, First));
	assert((World.Iterations() == std::vector<uint32_t>{7, 5, 3}));
	const std::map<uint32_t, FBytes> SamePortal = World.Read(EDatOverlayFile::Portal);
	assert(SamePortal.at(0x01000100u) == FBytes{200} && SamePortal.at(0x01000103u) == FBytes{201} &&
		SamePortal.at(0x01000102u) == FBytes(70000, 101));
	assert(!World.Read(EDatOverlayFile::Cell).count(0x05070100u));
}

static void CheckStatedDats(const std::filesystem::path& Root)
{
	const FWorld World = MakeWorld(Root);
	FServer Server;
	Server.Line("DAT cell");
	Server.Line("DEL 01000000 FFFF0000");
	Server.Line("DEL 00000101 8000FFFF"); // every second room in half the world, by a mask with a gap
	Server.Record(0x0420FFFEu, 4, {1});
	Server.Line("DAT portal");
	Server.Record(0x04200100u, 6, {2});
	Server.Line("DAT highres");
	Server.Record(0x06000001u, 6, {3});
	// The high-resolution DAT's record is not wanted.
	assert(InstallAll(World, Server) == 2);
	const std::map<uint32_t, FBytes> Portal = World.Read(EDatOverlayFile::Portal);
	assert(Portal.at(0x04200100u) == FBytes{2} && Portal.at(0x06000001u) == FBytes{3} && Portal.count(0x01000100u));
	const std::map<uint32_t, FBytes> Cell = World.Read(EDatOverlayFile::Cell);
	assert(!Cell.count(0x01000100u) && !Cell.count(0x0100FFFFu) && Cell.at(0x04200100u) == FBytes{13} &&
		!Cell.count(0x04200101u) && Portal.count(0x01000101u));
	// Without the player's DATs there is nothing to lay records over.
	std::filesystem::remove(World.Dats / "client_cell_1.dat");
	FServerRecordInstall Install;
	std::string Error;
	assert(!Install.Begin(Server.Manifest(), World.Overlay, World.Dats, Error) && !Error.empty());
}

int main()
{
	const std::filesystem::path Root = std::filesystem::temp_directory_path() /
		("ac_server_records_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	CheckSha256();
	CheckManifest();
	CheckInstall(Root / "install");
	CheckStatedDats(Root / "stated");
	std::error_code Error;
	std::filesystem::remove_all(Root, Error);
	std::puts("server_records_test passed");
	return 0;
}

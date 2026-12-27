#include "AcRetailBuildingShells.h"

#include "AcBridgeLog.h"
#include "AcCore/AcDatOverlay.h"
#include "AcDatRoomSurface.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

#include <filesystem>
#include <vector>

const TMap<uint32, FString>& AcRetailBuildingShells::RetailDigests()
{
	// From the retail portal DAT (iteration 2072).
	static const TMap<uint32, FString> Digests = {
		// Building shells: the six surround shells, the bronze monument, the general store, the
		// cottage, the plain cottage and the advocate memorial. The Ancient Sanctuary
		// (0x01000F69, rooms 0x0D0003D6) has its own owner, AcAncientSanctuary.
		{0x0100081C, TEXT("5a305eee8a3dfb3574539415495462c90c84b6b4")},
		{0x01000827, TEXT("7e3a55599f376f1ee420337d27c164c5164a907f")},
		{0x0100082E, TEXT("c54852b95a48b487d6113f6e7dc9289a6109ea20")},
		{0x01000830, TEXT("567ceea7fa4dae14728e8c1786a223259f75022c")},
		{0x01000C17, TEXT("28cb5e7e23a661c400da841316b6a55683098dc4")},
		{0x01000C1E, TEXT("20b74141393a5d7e1a411058b43a1d517df98953")},
		{0x01002A1B, TEXT("ed0105d85a69941ba3174955a01e80d6992b1774")},
		{0x01000A2B, TEXT("bb881bd9919f213c0808c20974e33997103c33be")},
		{0x01000BC3, TEXT("6efa91b93f45f8a4643dc58761350fe0c3c1e882")},
		{0x01002232, TEXT("b5e7dce6b902040f8f7a87e88cec302215ef0c97")},
		{0x0100213F, TEXT("4019592daa7d084b6fa64b799ad4cc5a612358ae")},
		// Room Environments: the tailor, mage, fletcher, smith and tavern rooms, the cottages'
		// rooms and the bronze monument's basement.
		{0x0D0002F8, TEXT("026a4b7fe3c9571e0e8d79ac62a3163f6958800f")},
		{0x0D0002F9, TEXT("e3f956a5fc360e8b60865045fef3e172c6f8eb4a")},
		{0x0D0002FA, TEXT("b9133d6f0396b77d45359ec5fe3020f26fb6838b")},
		{0x0D0002FB, TEXT("7e61250a0cc223d773eaa0cd3a5de9f035261422")},
		{0x0D00033D, TEXT("bca549437376ee562ebd3b88107218a80c159127")},
		{0x0D000348, TEXT("7d36667f65c314e563f47cbaaadb1615c32e390d")},
		{0x0D00034E, TEXT("2333e5a32097c9ce83edaed875a22c5f4f6c2ee5")},
		{0x0D00034F, TEXT("4903c4a0f94000ca065fcc6b392b324325e0e730")},
		{0x0D0004C7, TEXT("0c467dfc79ddfcd225468425d739121c19238e38")},
		{0x0D00052A, TEXT("264a70b75dd7cac77719b2c186e438963c92d1f8")},
		// Structure setups the rooms and streets place: braces, joinery, columns, the forge, the well.
		{0x01000AEF, TEXT("4cad09b8d65ed1d200a2c28b558cf9651b370fa9")},
		{0x0100081A, TEXT("dd3eb577df43fb6217947059cc18eb588d2b48ea")},
		{0x01000C16, TEXT("a5be1f989d4101d49eb1da3306040a62c11f8d97")},
		{0x01000C20, TEXT("dde8ae557f03aae808a563c8129be1919df81990")},
		{0x0200020E, TEXT("3a32e6386a6d4c4ae7f9e24887a68e3fc7b0c01b")},
		{0x02000279, TEXT("256aa1280ffd97acd461c1cfc53dde80f99f4bec")},
		{0x020003C7, TEXT("ed1ca53c4f4b67878b2286a2ed10f59789a0c6d7")},
		{0x0200040B, TEXT("a516b92b6a5ab6a127ac51e01138066b5d73dc2b")},
		{0x02000180, TEXT("91883ac1c4a4dc7777f1cef61076c370fd63d9b2")},
		{0x020006EF, TEXT("4ee5b77ebd78220073f2514eed63102e26edb584")}, // the founding banner
		{0x020001B4, TEXT("fd7c1e5a78e86dd98ed3832d2864fc3f9301bf09")}, // the general store stairs
		{0x02000278, TEXT("8f4822fb733c5ba41e5c59222b6224cfce4afd28")},
		{0x01000BC6, TEXT("26551ea85091f9984bf2dbaecbfc139fc382e71d")}, // cottage truss and timber
		{0x01000BC7, TEXT("d7770dd18effdb82d04916f4ff0c0671e75c99f8")},
		{0x01000BC9, TEXT("5e94bbc563272d90fdd6746ef4480386db1afbc7")}, // general store beam
		// Trade props (AcHoltburgTradeProps), replaced wherever they are placed.
		{0x01000075, TEXT("2378e331be56241bfb4b84bcfbb5e855c873252e")},
		{0x01000C00, TEXT("eb790ae37eab31ffe3565198d107d67ba3d9674f")},
		{0x02000FB4, TEXT("5bc77d546a98af6b84b4ce96e5e8ea7bbca85724")},
		{0x0100069A, TEXT("daa31f476abc00fd2558794a8b4268c2b495834e")},
		{0x01000E0E, TEXT("aee48a9680b71a404143753e2282dcde459684c9")},
		{0x020000F8, TEXT("affa471fc373e201ab0e9f9165869baedc7046e6")},
		{0x02000179, TEXT("43bd678d844547a78326d87af444c3b5011e04f0")},
		{0x020001C0, TEXT("0107220310f5257c55ac7f59940c57fe0c5268ac")},
		{0x0200022D, TEXT("3128963bb7f24d061b7e15cdba4283f408fdd7fd")},
	};
	return Digests;
}

bool AcRetailBuildingShells::IsSharedBuilding(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x0100081C: case 0x01000827: case 0x0100082E: case 0x01000830: case 0x01000C17: case 0x01000C1E:
	case 0x01002A1B: case 0x01000A2B: case 0x01000BC3: case 0x01002232:
		return true;
	default:
		return false;
	}
}

FString AcRetailBuildingShells::RecordDigest(TConstArrayView<uint8> Record)
{
	constexpr int32 IdBytes = 4;
	if (Record.Num() <= IdBytes)
	{
		return FString();
	}
	uint8 Hash[FSHA1::DigestSize] = {};
	FSHA1::HashBuffer(Record.GetData() + IdBytes, Record.Num() - IdBytes, Hash);
	return BytesToHex(Hash, FSHA1::DigestSize).ToLower();
}

bool AcRetailBuildingShells::ShouldDress(bool bRetailWorld, uint32 RecordId,
	TFunctionRef<bool(TArray<uint8>&)> ReadRecord, const TMap<uint32, FString>& Expected)
{
	if (bRetailWorld)
	{
		return true;
	}
	const FString* Digest = Expected.Find(RecordId);
	TArray<uint8> Record;
	return Digest && ReadRecord(Record) && RecordDigest(Record) == *Digest;
}

bool AcRetailBuildingShells::FRecordChecks::CanDress(const FString& DatDirectory, uint32 RecordId,
	const TMap<uint32, FString>& Expected)
{
	if (DatDirectory.IsEmpty())
	{
		return false;
	}
	const uint64 Generation = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Portal);
	if (Directory != DatDirectory || PortalGeneration != Generation)
	{
		Reset();
		Directory = DatDirectory;
		PortalGeneration = Generation;
	}
	if (const bool* Answer = Known.Find(RecordId))
	{
		return *Answer;
	}
	const bool bDress = ShouldDress(false, RecordId, [&DatDirectory, RecordId](TArray<uint8>& OutRecord)
	{
		std::vector<uint8> Bytes;
		if (!AcDatRoom::ReadPortalRecord(std::filesystem::path(*(DatDirectory / TEXT("client_portal.dat"))), RecordId, Bytes))
		{
			return false;
		}
		OutRecord.Append(Bytes.data(), static_cast<int32>(Bytes.size()));
		return true;
	}, Expected);
	if (Expected.Contains(RecordId))
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("shared building finishes for record 0x%08X: %s"), RecordId,
			bDress ? TEXT("matches retail") : TEXT("differs from retail or is unreadable; keeping the server's own"));
	}
	Known.Add(RecordId, bDress);
	return bDress;
}

void AcRetailBuildingShells::FRecordChecks::Reset()
{
	Known.Reset();
}

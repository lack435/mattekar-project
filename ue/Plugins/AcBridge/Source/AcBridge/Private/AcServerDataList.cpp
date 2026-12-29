#include "AcServerDataList.h"

#include "AcLobbyStore.h"
#include "Misc/Base64.h"
#include "Misc/CString.h"

THIRD_PARTY_INCLUDES_START
#define UI UI_ST
#include <openssl/evp.h>
#include <openssl/x509.h>
#undef UI
THIRD_PARTY_INCLUDES_END

static const TCHAR* const AcServerDataListHeader = TEXT("MATTEKAR-SERVER-DATA 1");
static const ANSICHAR AcServerDataListSignature[] = "\nSIG ";

const TCHAR* AcServerDataList::GetProductionPublicKey()
{
	return TEXT("MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEmn7eVOixDEg05rvugClIt4nqVm7qyjVog9achxjCQAODB/2/diJJFO/l5l4LayIM7UA6m09ut32zGH++VKiDXw==");
}

const FAcServerDataEntry* FAcServerDataList::Find(const FString& Host, int32 Port) const
{
	return Servers.FindByPredicate([&Host, Port](const FAcServerDataEntry& Entry)
	{
		return Entry.Port == Port && Entry.Host.Equals(Host, ESearchCase::IgnoreCase);
	});
}

static bool IsAcServerDataSigned(TConstArrayView<uint8> Text, const FString& Signature, const FString& PublicKey)
{
	TArray<uint8> SignatureBytes;
	TArray<uint8> KeyBytes;
	if (!FBase64::Decode(Signature, SignatureBytes) || !FBase64::Decode(PublicKey, KeyBytes) ||
		SignatureBytes.IsEmpty() || KeyBytes.IsEmpty())
	{
		return false;
	}
	const unsigned char* KeyData = KeyBytes.GetData();
	EVP_PKEY* Key = d2i_PUBKEY(nullptr, &KeyData, KeyBytes.Num());
	EVP_MD_CTX* Context = EVP_MD_CTX_new();
	const bool bSigned = Key && Context && EVP_PKEY_base_id(Key) == EVP_PKEY_EC &&
		EVP_DigestVerifyInit(Context, nullptr, EVP_sha256(), nullptr, Key) == 1 &&
		EVP_DigestVerify(Context, SignatureBytes.GetData(), SignatureBytes.Num(), Text.GetData(), Text.Num()) == 1;
	EVP_MD_CTX_free(Context);
	EVP_PKEY_free(Key);
	return bSigned;
}

static bool IsAcServerDataUrl(const FString& Url, bool bAllowPlainHttp)
{
	const bool bScheme = Url.StartsWith(TEXT("https://"), ESearchCase::CaseSensitive) ||
		(bAllowPlainHttp && Url.StartsWith(TEXT("http://"), ESearchCase::CaseSensitive));
	int32 Unused = 0;
	return bScheme && Url.Len() <= 512 && !Url.FindChar(TEXT('@'), Unused) && !Url.FindChar(TEXT('?'), Unused) &&
		!Url.FindChar(TEXT('#'), Unused) && !Url.FindChar(TEXT('\\'), Unused);
}

static bool ReadAcServerDataLine(const TArray<FString>& Words, bool bAllowPlainHttp, FAcServerDataEntry& OutEntry)
{
	FString PortText;
	if (Words.Num() < 3 || !Words[1].Split(TEXT(":"), &OutEntry.Host, &PortText) || !PortText.IsNumeric())
	{
		return false;
	}
	OutEntry.Port = FCString::Atoi(*PortText);
	OutEntry.BaseUrl = Words[2];
	while (OutEntry.BaseUrl.EndsWith(TEXT("/")))
	{
		OutEntry.BaseUrl.LeftChopInline(1, EAllowShrinking::No);
	}
	return AcLobbyStore::IsValidHost(OutEntry.Host) && AcLobbyStore::IsValidPort(OutEntry.Port) &&
		IsAcServerDataUrl(OutEntry.BaseUrl, bAllowPlainHttp);
}

bool AcServerDataList::Read(TConstArrayView<uint8> Bytes, const FString& PublicKey, bool bAllowPlainHttp,
	FAcServerDataList& OutList, FString& OutError)
{
	OutList = {};
	OutError.Reset();
	if (Bytes.Num() > MaximumBytes || Bytes.ContainsByPredicate([](uint8 Byte) { return Byte >= 0x7F || (Byte < 0x20 && Byte != '\n'); }))
	{
		OutError = TEXT("it is not a list");
		return false;
	}
	const FString Whole = FString::ConstructFromPtrSize(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const int32 SignatureLine = Whole.Find(ANSI_TO_TCHAR(AcServerDataListSignature), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	if (!Whole.StartsWith(FString(AcServerDataListHeader) + TEXT("\n"), ESearchCase::CaseSensitive) || SignatureLine == INDEX_NONE)
	{
		OutError = TEXT("it is not a list");
		return false;
	}
	const int32 SignedLength = SignatureLine + 1;
	const FString Signature = Whole.Mid(SignatureLine + UE_ARRAY_COUNT(AcServerDataListSignature) - 1).TrimEnd();
	if (!IsAcServerDataSigned(Bytes.Left(SignedLength), Signature, PublicKey))
	{
		OutError = TEXT("its signature does not fit");
		return false;
	}
	FAcServerDataList List;
	TArray<FString> Lines;
	Whole.Left(SignedLength).ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		TArray<FString> Words;
		Line.ParseIntoArray(Words, TEXT(" "));
		FAcServerDataEntry Entry;
		if (Words.Num() == 2 && Words[0] == TEXT("NUMBER") && Words[1].IsNumeric())
		{
			List.Number = static_cast<uint32>(FMath::Clamp<int64>(FCString::Atoi64(*Words[1]), 0, MAX_uint32));
		}
		else if (Words.Num() == 2 && Words[0] == TEXT("DATE"))
		{
			List.Date = Words[1];
		}
		else if (Words.Num() > 0 && Words[0] == TEXT("SERVER") && ReadAcServerDataLine(Words, bAllowPlainHttp, Entry))
		{
			List.Servers.Add(MoveTemp(Entry));
		}
		// Any other line is a later version's.
	}
	if (List.Number == 0)
	{
		OutError = TEXT("it has no number");
		return false;
	}
	OutList = MoveTemp(List);
	return true;
}

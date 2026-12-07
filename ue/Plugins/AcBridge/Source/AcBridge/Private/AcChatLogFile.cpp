#include "AcChatLogFile.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

FAcChatLogFile::FAcChatLogFile() = default;

FAcChatLogFile::~FAcChatLogFile()
{
	Close();
}

bool FAcChatLogFile::Open(const FString& Path)
{
	Close();
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	// fopen creates the file but not its folder: a name in a missing folder fails, as on stock.
	if (Path.IsEmpty() || !PlatformFile.DirectoryExists(*FPaths::GetPath(Path)))
	{
		return false;
	}
	Handle.Reset(PlatformFile.OpenWrite(*Path, /*bAppend=*/true, /*bAllowRead=*/true));
	return Handle.IsValid();
}

bool FAcChatLogFile::WriteLine(const FString& Line)
{
	if (!Handle)
	{
		return false;
	}
	// Text mode turns retail's "\n" into CRLF.
	TArray<uint8> Bytes = ToWindows1252(Line);
	Bytes.Add('\r');
	Bytes.Add('\n');
	return Handle->Write(Bytes.GetData(), Bytes.Num()) && Handle->Flush();
}

void FAcChatLogFile::Close()
{
	Handle.Reset();
}

FString FAcChatLogFile::WithDefaultExtension(const FString& Name)
{
	return FPaths::GetExtension(Name).IsEmpty() ? Name + TEXT(".txt") : Name;
}

/** Windows-1252's bytes 0x80-0x9F, as code points; 0 where the code page has none. */
static constexpr uint16 Windows1252High[32] = {
	0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
	0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
};

TArray<uint8> FAcChatLogFile::ToWindows1252(const FString& Text)
{
	TArray<uint8> Bytes;
	Bytes.Reserve(Text.Len());
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const uint32 Code = static_cast<uint32>(Text[Index]);
		if (Code < 0x80 || (Code >= 0xA0 && Code <= 0xFF))
		{
			Bytes.Add(static_cast<uint8>(Code));
			continue;
		}
		int32 Found = INDEX_NONE;
		for (int32 High = 0; High < UE_ARRAY_COUNT(Windows1252High); ++High)
		{
			if (Windows1252High[High] != 0 && Windows1252High[High] == Code)
			{
				Found = High;
				break;
			}
		}
		Bytes.Add(Found != INDEX_NONE ? static_cast<uint8>(0x80 + Found) : static_cast<uint8>('?'));
		// A surrogate pair is one character, so one '?'.
		if (Code >= 0xD800 && Code <= 0xDBFF && Index + 1 < Text.Len() && Text[Index + 1] >= 0xDC00 && Text[Index + 1] <= 0xDFFF)
		{
			++Index;
		}
	}
	return Bytes;
}

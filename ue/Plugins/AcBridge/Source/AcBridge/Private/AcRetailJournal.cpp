#include "AcRetailJournal.h"

#include "AcMapRetailLayout.h"
#include "Algo/StableSort.h"
#include "HAL/FileManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Util/AcAtomicFile.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <string>

namespace AcRetailJournal
{
	// A line as the client's fgets reads it: at most this many bytes, through its newline.
	static constexpr int32 MaxLineBytes = 0x834 - 1;
	static constexpr const char* TagDelimiters = " \t\n\r";
	static constexpr const char* TextDelimiters = "\n\r";

	// A world's or character's name that stays inside one file name: not empty, no "..", and none of the characters
	// Windows forbids in a file name (the separators and the drive colon among them) or a control character.
	static bool IsSafeNamePart(const FString& Name)
	{
		if (Name.IsEmpty() || Name.Contains(TEXT("..")))
		{
			return false;
		}
		for (const TCHAR Character : Name)
		{
			if (Character < 0x20 || Character == 0x7F || FCString::Strchr(TEXT("<>:\"/\\|?*"), Character))
			{
				return false;
			}
		}
		return true;
	}

	bool MakeFilePath(const FString& Directory, const FString& World, const FString& Character, FString& OutPath)
	{
		OutPath.Empty();
		if (Directory.IsEmpty() || !IsSafeNamePart(World) || !IsSafeNamePart(Character))
		{
			return false;
		}
		const FString Path = FPaths::Combine(Directory, FString::Printf(TEXT("Journal-%s-%s.txt"), *World, *Character));
		// The file stands in the journal's folder itself, nowhere else.
		FString Parent = FPaths::GetPath(Path);
		FString Folder = Directory;
		FPaths::NormalizeDirectoryName(Parent);
		FPaths::NormalizeDirectoryName(Folder);
		if (!Parent.Equals(Folder, ESearchCase::IgnoreCase))
		{
			return false;
		}
		OutPath = Path;
		return true;
	}

	FString DecodeNarrow(TConstArrayView<uint8> Bytes, uint32 CodePage)
	{
		if (Bytes.IsEmpty())
		{
			return FString();
		}
#if PLATFORM_WINDOWS
		const char* Narrow = reinterpret_cast<const char*>(Bytes.GetData());
		const int32 Length = ::MultiByteToWideChar(CodePage, 0, Narrow, Bytes.Num(), nullptr, 0);
		FString Text;
		if (Length > 0)
		{
			TArray<TCHAR, TInlineAllocator<256>> Wide;
			Wide.SetNumZeroed(Length);
			::MultiByteToWideChar(CodePage, 0, Narrow, Bytes.Num(), reinterpret_cast<wchar_t*>(Wide.GetData()), Length);
			Text = FString(Length, Wide.GetData());
		}
		return Text;
#else
		// Latin-1 where there is no ANSI code page to ask.
		FString Text;
		for (const uint8 Byte : Bytes)
		{
			Text.AppendChar(static_cast<TCHAR>(Byte));
		}
		return Text;
#endif
	}

	void AppendNarrow(const FString& Text, TArray<uint8>& OutBytes, uint32 CodePage)
	{
		if (Text.IsEmpty())
		{
			return;
		}
#if PLATFORM_WINDOWS
		const wchar_t* Wide = reinterpret_cast<const wchar_t*>(*Text);
		const int32 Length = ::WideCharToMultiByte(CodePage, 0, Wide, Text.Len(), nullptr, 0, "?", nullptr);
		if (Length > 0)
		{
			const int32 Start = OutBytes.AddUninitialized(Length);
			::WideCharToMultiByte(CodePage, 0, Wide, Text.Len(), reinterpret_cast<char*>(OutBytes.GetData() + Start), Length,
				"?", nullptr);
		}
#else
		for (const TCHAR Character : Text)
		{
			OutBytes.Add(Character <= 0xFF ? static_cast<uint8>(Character) : static_cast<uint8>('?'));
		}
#endif
	}

	// strtok: the next run of characters not in Delimiters from InOutPosition, which moves past the delimiter that ended
	// it. False (and at the end) when none is left.
	static bool NextToken(const std::string& Line, size_t& InOutPosition, const char* Delimiters, std::string& OutToken)
	{
		const size_t Start = Line.find_first_not_of(Delimiters, InOutPosition);
		if (Start == std::string::npos)
		{
			InOutPosition = Line.size();
			return false;
		}
		const size_t End = Line.find_first_of(Delimiters, Start);
		OutToken = Line.substr(Start, End == std::string::npos ? std::string::npos : End - Start);
		InOutPosition = End == std::string::npos ? Line.size() : End + 1;
		return true;
	}

	static bool ScanInt(const std::string& Token, int32& OutValue)
	{
		char* End = nullptr;
		const long Value = std::strtol(Token.c_str(), &End, 10);
		if (End == Token.c_str())
		{
			return false;
		}
		OutValue = static_cast<int32>(Value);
		return true;
	}

	static bool ScanDouble(const std::string& Token, double& OutValue)
	{
		char* End = nullptr;
		const double Value = std::strtod(Token.c_str(), &End);
		if (End == Token.c_str())
		{
			return false;
		}
		OutValue = Value;
		return true;
	}

	static FString TextValue(const std::string& Line, size_t Position)
	{
		std::string Token;
		if (!NextToken(Line, Position, TextDelimiters, Token))
		{
			return FString();
		}
		return DecodeNarrow(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Token.data()), static_cast<int32>(Token.size())));
	}

	bool ParsePages(TConstArrayView<uint8> Bytes, TArray<FPage>& OutPages)
	{
		OutPages.Reset();
		// Text mode: CR LF reads as LF, and a Ctrl-Z ends the file.
		std::string Text;
		Text.reserve(Bytes.Num());
		for (int32 Index = 0; Index < Bytes.Num(); ++Index)
		{
			const uint8 Byte = Bytes[Index];
			if (Byte == 0x1Au)
			{
				break;
			}
			if (Byte == '\r' && Index + 1 < Bytes.Num() && Bytes[Index + 1] == '\n')
			{
				continue;
			}
			Text.push_back(static_cast<char>(Byte));
		}
		size_t Position = 0;
		while (Position < Text.size())
		{
			size_t End = Position;
			while (End < Text.size() && static_cast<int32>(End - Position) < MaxLineBytes)
			{
				if (Text[End++] == '\n')
				{
					break;
				}
			}
			std::string Line = Text.substr(Position, End - Position);
			Position = End;
			// The line is a C string: a NUL ends it.
			if (const size_t Nul = Line.find('\0'); Nul != std::string::npos)
			{
				Line.resize(Nul);
			}
			size_t Cursor = 0;
			std::string Tag;
			if (!NextToken(Line, Cursor, TagDelimiters, Tag))
			{
				continue;
			}
			if (Tag == "<NEWP>")
			{
				FPage& Page = OutPages.AddDefaulted_GetRef();
				Page.PageNumber = OutPages.Num();
				continue;
			}
			if (OutPages.IsEmpty())
			{
				// The file does not start a page: retail's "Problem loading journal" and the load stops.
				return false;
			}
			FPage& Page = OutPages.Last();
			std::string Value;
			if (Tag == "<LABE>")
			{
				Page.Label = TextValue(Line, Cursor);
			}
			else if (Tag == "<TITL>")
			{
				Page.Title = TextValue(Line, Cursor);
			}
			else if (Tag == "<NOTE>")
			{
				Page.Notes = TextValue(Line, Cursor).Replace(TEXT("\t"), TEXT("\n"));
			}
			else if (Tag == "<DAYS>" || Tag == "<HOUR>" || Tag == "<MINU>" || Tag == "<PNUM>")
			{
				int32 Number = 0;
				if (NextToken(Line, Cursor, TagDelimiters, Value) && ScanInt(Value, Number))
				{
					// <PNUM> is read and dropped: pages number by their order.
					int32* Field = Tag == "<DAYS>" ? &Page.Days : Tag == "<HOUR>" ? &Page.Hours : Tag == "<MINU>" ? &Page.Minutes : nullptr;
					if (Field)
					{
						*Field = Number;
					}
				}
			}
			else if (Tag == "<LOC?>" || Tag == "<TIM?>")
			{
				const bool bTrue = NextToken(Line, Cursor, TagDelimiters, Value) && Value == "TRUE";
				(Tag == "<LOC?>" ? Page.bLocationSet : Page.bTimerRunning) = bTrue;
			}
			else if (Tag == "<LOCX>" || Tag == "<LOCY>" || Tag == "<TIME>")
			{
				double Number = 0.0;
				if (NextToken(Line, Cursor, TagDelimiters, Value) && ScanDouble(Value, Number))
				{
					(Tag == "<LOCX>" ? Page.EastWest : Tag == "<LOCY>" ? Page.NorthSouth : Page.TimerEnd) = Number;
				}
			}
		}
		return true;
	}

	static void AppendLine(TArray<uint8>& OutBytes, const char* Tag, const FString& Value)
	{
		// Text mode writes each newline as CR LF.
		while (*Tag)
		{
			OutBytes.Add(static_cast<uint8>(*Tag++));
		}
		OutBytes.Add(' ');
		AppendNarrow(Value, OutBytes);
		OutBytes.Add('\r');
		OutBytes.Add('\n');
	}

	static FString FormatFloat(double Value)
	{
		// The C runtime's "%f", as the client's sprintf writes it.
		char Buffer[512];
		std::snprintf(Buffer, sizeof(Buffer), "%f", Value);
		return FString(ANSI_TO_TCHAR(Buffer));
	}

	TArray<uint8> WritePages(TConstArrayView<FPage> Pages)
	{
		TArray<uint8> Bytes;
		const auto Flag = [](bool bValue) { return FString(bValue ? TEXT("TRUE") : TEXT("FALSE")); };
		for (const FPage& Page : Pages)
		{
			for (const char Character : {'<', 'N', 'E', 'W', 'P', '>', '\r', '\n'})
			{
				Bytes.Add(static_cast<uint8>(Character));
			}
			AppendLine(Bytes, "<LABE>", Page.Label);
			AppendLine(Bytes, "<TITL>", Page.Title);
			// The notes keep to one line: each newline is written as a tab.
			AppendLine(Bytes, "<NOTE>", Page.Notes.Replace(TEXT("\n"), TEXT("\t")));
			AppendLine(Bytes, "<DAYS>", FString::Printf(TEXT("%d"), Page.Days));
			AppendLine(Bytes, "<HOUR>", FString::Printf(TEXT("%d"), Page.Hours));
			AppendLine(Bytes, "<MINU>", FString::Printf(TEXT("%d"), Page.Minutes));
			AppendLine(Bytes, "<LOC?>", Flag(Page.bLocationSet));
			AppendLine(Bytes, "<LOCX>", FormatFloat(Page.EastWest));
			AppendLine(Bytes, "<LOCY>", FormatFloat(Page.NorthSouth));
			AppendLine(Bytes, "<TIM?>", Flag(Page.bTimerRunning));
			AppendLine(Bytes, "<TIME>", FormatFloat(Page.TimerEnd));
			Bytes.Add('\r');
			Bytes.Add('\n');
		}
		return Bytes;
	}

	ELoadResult LoadFile(const FString& Path, TArray<FPage>& OutPages)
	{
		OutPages.Reset();
		if (!IFileManager::Get().FileExists(*Path))
		{
			return ELoadResult::Missing;
		}
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path))
		{
			return ELoadResult::Unreadable;
		}
		return ParsePages(Bytes, OutPages) ? ELoadResult::Loaded : ELoadResult::NoNewPage;
	}

	bool SaveFile(const FString& Path, TConstArrayView<FPage> Pages)
	{
		const TArray<uint8> Bytes = WritePages(Pages);
		return AcUtil::AcWriteFileAtomically(Path, Bytes) == AcUtil::EAcAtomicWriteResult::Written;
	}

	int32 ReadBoxNumber(const FString& Text)
	{
		// wcstoul in base 0, its unsigned long stored in the page's int.
		return static_cast<int32>(static_cast<uint32>(FCString::Strtoui64(*Text, nullptr, 0)));
	}

	FString FormatDuration(uint32 Seconds)
	{
		constexpr uint32 Month = 30u * 86400u;
		FString Text;
		const auto Unit = [&Text](uint32 Value, const TCHAR* Suffix, bool bAlways)
		{
			if (Value != 0u || bAlways)
			{
				Text += FString::Printf(TEXT("%u%s "), Value, Suffix);
			}
		};
		Unit(Seconds / Month, TEXT("mo"), false);
		Unit(Seconds % Month / 86400u, TEXT("d"), false);
		Unit(Seconds % 86400u / 3600u, TEXT("h"), false);
		Unit(Seconds % 3600u / 60u, TEXT("m"), false);
		Unit(Seconds % 60u, TEXT("s"), true);
		Text.LeftChopInline(1);
		return Text;
	}

	FString FormatTimer(bool bRunning, double TimerEnd, double Now)
	{
		if (!bRunning || !(TimerEnd > 0.0))
		{
			return TEXT("None");
		}
		// The whole seconds left, truncated toward zero.
		const double Left = FMath::Clamp(TimerEnd - Now, -2147483648.0, 2147483647.0);
		const int32 Seconds = static_cast<int32>(Left);
		return Seconds <= 0 ? FString(TEXT("Ready")) : FormatDuration(static_cast<uint32>(Seconds));
	}

	FString FormatLocation(const FPage& Page)
	{
		return Page.bLocationSet ? AcMapRetail::FormatCoordinates(Page.EastWest, Page.NorthSouth) : FString(TEXT("None"));
	}

	FString FormatPageNumber(int32 PageNumber)
	{
		return FString::Printf(TEXT("~ %d ~"), FMath::Max(PageNumber, 1));
	}

	bool MatchesSearch(const FPage& Page, const FString& Text)
	{
		return Text.IsEmpty() || Page.Label.Contains(Text, ESearchCase::IgnoreCase) ||
			Page.Title.Contains(Text, ESearchCase::IgnoreCase) || Page.Notes.Contains(Text, ESearchCase::IgnoreCase);
	}

	static int32 CompareLowered(const FString& Left, const FString& Right)
	{
		return FCString::Strcmp(*Left.ToLower(), *Right.ToLower());
	}

	TArray<int32> ListPages(TConstArrayView<FPage> Pages, const FString& Filter, ESort Sort, bool bReverse)
	{
		TArray<const FPage*> Rows;
		for (const FPage& Page : Pages)
		{
			if (MatchesSearch(Page, Filter))
			{
				Rows.Add(&Page);
			}
		}
		const auto Less = [Sort](const FPage& Left, const FPage& Right)
		{
			switch (Sort)
			{
			case ESort::Title:
				return CompareLowered(Left.Title, Right.Title) < 0;
			case ESort::Label:
				return CompareLowered(Left.Label, Right.Label) < 0;
			case ESort::Timer:
				// Running pages first, the earliest end first; then the stopped ones by number.
				if (Left.bTimerRunning != Right.bTimerRunning)
				{
					return Left.bTimerRunning;
				}
				return Left.bTimerRunning ? Left.TimerEnd < Right.TimerEnd : Left.PageNumber < Right.PageNumber;
			case ESort::Number:
			default:
				return Left.PageNumber < Right.PageNumber;
			}
		};
		Algo::StableSort(Rows, [&Less, bReverse](const FPage* Left, const FPage* Right)
		{
			return bReverse ? Less(*Right, *Left) : Less(*Left, *Right);
		});
		TArray<int32> Numbers;
		Numbers.Reserve(Rows.Num());
		for (const FPage* Page : Rows)
		{
			Numbers.Add(Page->PageNumber);
		}
		return Numbers;
	}

	void FJournal::Reset(TArray<FPage> InPages)
	{
		Pages = MoveTemp(InPages);
		if (Pages.IsEmpty())
		{
			Pages.AddDefaulted();
		}
		for (int32 Index = 0; Index < Pages.Num(); ++Index)
		{
			Pages[Index].PageNumber = Index + 1;
		}
		GotoPage(1);
	}

	void FJournal::SaveThisPage()
	{
		Info.Label = GetBox(EBox::Label);
		Info.Title = GetBox(EBox::Title);
		Info.Notes = GetBox(EBox::Notes);
		Info.Days = ReadBoxNumber(GetBox(EBox::Days));
		Info.Hours = ReadBoxNumber(GetBox(EBox::Hours));
		Info.Minutes = ReadBoxNumber(GetBox(EBox::Minutes));
		if (Pages.IsValidIndex(CurrentPage - 1))
		{
			Pages[CurrentPage - 1] = Info;
		}
	}

	void FJournal::GotoPage(int32 PageNumber)
	{
		if (!Pages.IsValidIndex(PageNumber - 1))
		{
			return;
		}
		CurrentPage = PageNumber;
		Info = Pages[PageNumber - 1];
		SetBox(EBox::Label, Info.Label);
		SetBox(EBox::Title, Info.Title);
		SetBox(EBox::Notes, Info.Notes);
		SetBox(EBox::Days, FString::Printf(TEXT("%d"), Info.Days));
		SetBox(EBox::Hours, FString::Printf(TEXT("%d"), Info.Hours));
		SetBox(EBox::Minutes, FString::Printf(TEXT("%d"), Info.Minutes));
	}

	void FJournal::Previous()
	{
		SaveThisPage();
		if (CurrentPage != 1)
		{
			GotoPage(CurrentPage - 1);
		}
	}

	void FJournal::Next()
	{
		SaveThisPage();
		if (CurrentPage < Pages.Num())
		{
			GotoPage(CurrentPage + 1);
		}
	}

	void FJournal::First()
	{
		SaveThisPage();
		GotoPage(1);
	}

	void FJournal::Last()
	{
		SaveThisPage();
		GotoPage(Pages.Num());
	}

	void FJournal::New()
	{
		SaveThisPage();
		FPage& Page = Pages.AddDefaulted_GetRef();
		Page.PageNumber = Pages.Num();
		GotoPage(Pages.Num());
	}

	void FJournal::ToggleTimer(double Now)
	{
		if (Info.bTimerRunning)
		{
			Info.TimerEnd = 0.0;
			Info.bTimerRunning = false;
			return;
		}
		Info.Days = ReadBoxNumber(GetBox(EBox::Days));
		Info.Hours = ReadBoxNumber(GetBox(EBox::Hours));
		Info.Minutes = ReadBoxNumber(GetBox(EBox::Minutes));
		Info.TimerEnd = Now + Info.Days * 86400.0 + Info.Hours * 3600.0 + Info.Minutes * 60.0;
		Info.bTimerRunning = true;
	}

	void FJournal::RecordLocation(bool bKnown, double EastWest, double NorthSouth)
	{
		Info.bLocationSet = bKnown;
		Info.EastWest = bKnown ? EastWest : 0.0;
		Info.NorthSouth = bKnown ? NorthSouth : 0.0;
	}

	void FJournal::ClearCurrentPage()
	{
		FPage Blank;
		Blank.PageNumber = Info.PageNumber;
		if (Pages.IsValidIndex(CurrentPage - 1))
		{
			Pages[CurrentPage - 1] = Blank;
		}
		GotoPage(CurrentPage);
	}

	void FJournal::DeletePage(int32 PageNumber)
	{
		if (Pages.Num() == 1)
		{
			ClearCurrentPage();
			return;
		}
		if (!Pages.IsValidIndex(PageNumber - 1))
		{
			return;
		}
		Pages.RemoveAt(PageNumber - 1);
		for (int32 Index = 0; Index < Pages.Num(); ++Index)
		{
			Pages[Index].PageNumber = Index + 1;
		}
		GotoPage(1);
	}
}

#include "AcCore/AcUiLayoutState.h"

#include <algorithm>
#include <cstdio>
#include <type_traits>
#include <variant>

namespace AcCore
{
	// The player module's per-window options: an array of structs, element (window id - 1).
	static constexpr uint32_t WindowOptionsArray = 0x1000008Cu;
	static constexpr uint32_t WindowOptionsStruct = 0x1000008Bu;
	static constexpr uint32_t WindowX = 0x10000086u;
	static constexpr uint32_t WindowY = 0x10000087u;
	static constexpr uint32_t WindowWidth = 0x10000088u;
	static constexpr uint32_t WindowHeight = 0x10000089u;
	static constexpr uint32_t WindowVisibility = 0x1000008Au;
	static constexpr uint32_t WindowChatTextFilter = 0x1000007Fu;
	static constexpr uint32_t WindowChatTitle = 0x1000008Du;
	static constexpr uint32_t WindowOpacity = 0x10000080u;
	static constexpr uint32_t WindowInactiveOpacity = 0x10000081u;
	// The same two names at the archive's top level: the global chat opacities the Chat options page writes and every
	// chat window reads at login (PlayerModule::InqOption).
	static constexpr uint32_t GlobalChatRestingOpacity = 0x10000080u;
	static constexpr uint32_t GlobalChatActiveOpacity = 0x10000081u;
	static constexpr uint32_t UiLockBit = 0x01000000u;
	// A layout file line is read in pieces of at most this many characters, as fgets does.
	static constexpr size_t LayoutFileLineLimit = 0x833;

	using FProperty = FPlayerDescriptionGameplayProperty;
	using FProperties = FPlayerDescriptionGameplayProperties;

	static const FProperty* FindEntry(const std::vector<FProperty>& Entries, uint32_t Name)
	{
		for (const FProperty& Entry : Entries)
		{
			if (Entry.Name == Name)
			{
				return &Entry;
			}
		}
		return nullptr;
	}

	static FProperty* FindEntry(std::vector<FProperty>& Entries, uint32_t Name)
	{
		return const_cast<FProperty*>(FindEntry(static_cast<const std::vector<FProperty>&>(Entries), Name));
	}

	static const FProperties* FindWindowStruct(const FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId)
	{
		const FProperty* Array = FindEntry(Options.Properties.Entries, WindowOptionsArray);
		const auto* Elements = Array ? std::get_if<std::vector<FProperty>>(&Array->Value) : nullptr;
		if (WindowId == 0 || !Elements || WindowId > Elements->size())
		{
			return nullptr;
		}
		return std::get_if<FProperties>(&(*Elements)[WindowId - 1].Value);
	}

	FUiWindowOptions FindUiWindowOptions(const FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId)
	{
		FUiWindowOptions Result;
		const FProperties* Fields = FindWindowStruct(Options, WindowId);
		if (!Fields)
		{
			return Result;
		}
		const auto Read = [&](uint32_t Name, auto& OutField)
		{
			using FValue = typename std::decay_t<decltype(OutField)>::value_type;
			const FProperty* Entry = FindEntry(Fields->Entries, Name);
			if (const FValue* Value = Entry ? std::get_if<FValue>(&Entry->Value) : nullptr)
			{
				OutField = *Value;
			}
		};
		Read(WindowX, Result.X);
		Read(WindowY, Result.Y);
		Read(WindowWidth, Result.Width);
		Read(WindowHeight, Result.Height);
		Read(WindowVisibility, Result.Visibility);
		Read(WindowOpacity, Result.Opacity);
		Read(WindowInactiveOpacity, Result.InactiveOpacity);
		Read(WindowChatTextFilter, Result.ChatTextFilter);
		const FProperty* TitleEntry = FindEntry(Fields->Entries, WindowChatTitle);
		const auto* Title = TitleEntry ? std::get_if<FPlayerDescriptionStringInfo>(&TitleEntry->Value) : nullptr;
		if (Title && Title->WireOverride == 1)
		{
			Result.ChatTitle = Title->Literal;
		}
		return Result;
	}

	// GetChatOptionStructure: the array is created when absent and grows with empty structs up to the window.
	static FProperties& EnsureWindowStruct(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId)
	{
		FProperty* Array = FindEntry(Options.Properties.Entries, WindowOptionsArray);
		if (!Array)
		{
			FProperty Created;
			Created.Key = WindowOptionsArray;
			Created.Name = WindowOptionsArray;
			Created.Value = std::vector<FProperty>{};
			Options.Properties.Entries.push_back(std::move(Created));
			Array = &Options.Properties.Entries.back();
		}
		if (!std::holds_alternative<std::vector<FProperty>>(Array->Value))
		{
			Array->Value = std::vector<FProperty>{};
		}
		auto& Elements = std::get<std::vector<FProperty>>(Array->Value);
		while (Elements.size() < WindowId)
		{
			FProperty Element;
			Element.Name = WindowOptionsStruct;
			Element.Value = FProperties{};
			Elements.push_back(std::move(Element));
		}
		FProperty& Element = Elements[WindowId - 1];
		if (!std::holds_alternative<FProperties>(Element.Value))
		{
			Element.Name = WindowOptionsStruct;
			Element.Value = FProperties{};
		}
		return std::get<FProperties>(Element.Value);
	}

	// Stores a field as its wire type; true when the stored value changed.
	template <typename ValueType>
	static bool StoreField(FProperties& Fields, uint32_t Name, ValueType Value)
	{
		if (FProperty* Entry = FindEntry(Fields.Entries, Name))
		{
			const ValueType* Current = std::get_if<ValueType>(&Entry->Value);
			if (Current && *Current == Value)
			{
				return false;
			}
			Entry->Value = Value;
			return true;
		}
		FProperty Added;
		Added.Key = Name;
		Added.Name = Name;
		Added.Value = Value;
		Fields.Entries.push_back(std::move(Added));
		return true;
	}

	bool SetUiWindowPosition(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, int32_t X, int32_t Y)
	{
		if (WindowId == 0)
		{
			return false;
		}
		FProperties& Fields = EnsureWindowStruct(Options, WindowId);
		const bool bX = StoreField(Fields, WindowX, X);
		const bool bY = StoreField(Fields, WindowY, Y);
		return bX || bY;
	}

	bool SetUiWindowSize(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, int32_t Width, int32_t Height)
	{
		if (WindowId == 0)
		{
			return false;
		}
		FProperties& Fields = EnsureWindowStruct(Options, WindowId);
		const bool bWidth = StoreField(Fields, WindowWidth, Width);
		const bool bHeight = StoreField(Fields, WindowHeight, Height);
		return bWidth || bHeight;
	}

	bool IsUiWindowVisibilityKept(uint32_t WindowId)
	{
		switch (WindowId)
		{
		case 0x02u:
		case 0x03u:
		case 0x04u:
		case 0x05u:
		case 0x08u:
		case 0x0Au:
		case 0x0Cu:
		case 0x0Du:
			return true;
		default:
			return false;
		}
	}

	bool IsUiWindowBoxKept(uint32_t WindowId)
	{
		constexpr uint32_t SmartBoxWindowId = 0x10u;
		return WindowId != SmartBoxWindowId;
	}

	bool SetUiWindowVisibility(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, bool bShown)
	{
		if (WindowId == 0)
		{
			return false;
		}
		// The module's visibility is a byte property: 1 shown, 0 hidden.
		return StoreField<uint8_t>(EnsureWindowStruct(Options, WindowId), WindowVisibility,
			static_cast<uint8_t>(bShown ? 1 : 0));
	}

	bool SetUiWindowChatTextFilter(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, uint64_t Mask)
	{
		if (WindowId == 0)
		{
			return false;
		}
		return StoreField<uint64_t>(EnsureWindowStruct(Options, WindowId), WindowChatTextFilter, Mask);
	}

	bool SetUiWindowChatTitle(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId,
		std::u16string_view Title)
	{
		if (WindowId < 2 || WindowId > 5 || Title.empty() || Title.size() > 98)
		{
			return false;
		}
		FProperties& Fields = EnsureWindowStruct(Options, WindowId);
		FProperty* Entry = FindEntry(Fields.Entries, WindowChatTitle);
		if (const auto* Current = Entry ? std::get_if<FPlayerDescriptionStringInfo>(&Entry->Value) : nullptr;
			Current && Current->WireOverride == 1 && Current->Literal == Title)
		{
			return false;
		}
		if (!Entry)
		{
			Fields.Entries.push_back({WindowChatTitle, WindowChatTitle, {}});
			Entry = &Fields.Entries.back();
		}
		FPlayerDescriptionStringInfo Text;
		Text.WireOverride = 1;
		Text.Literal = Title;
		Entry->Value = std::move(Text);
		return true;
	}

	const std::vector<FUiChatFilterRow>& GetUiChatFilterRows()
	{
		static const std::vector<FUiChatFilterRow> Rows = {
			{"Gameplay", 0x0000000083912021ull, true},
			{"Combat", 0x0000000000600040ull, false},
			{"Magic", 0x0000000000020080ull, false},
			{"Area", 0x0000000000001004ull, false},
			{"Tells", 0x0000000000000018ull, false},
			{"Allegiance", 0x0000000000040C00ull, false},
			{"Fellowship", 0x0000000000080000ull, false},
			{"General", 0x0000000008000000ull, false},
			{"Trade", 0x0000000010000000ull, false},
			{"LFG", 0x0000000020000000ull, false},
			{"Roleplay", 0x0000000040000000ull, false},
			{"Society", 0x0000000100000000ull, false},
			{"Errors", 0x0000000004000000ull, false},
		};
		return Rows;
	}

	uint64_t GetUiChatFilterDefault(uint32_t WindowId)
	{
		switch (WindowId)
		{
		case 0x08u:
			return 0x00000000FBFFFFFFull;
		case 0x02u:
			return 0x101Cull;
		case 0x03u:
			return 0x40C00ull;
		case 0x04u:
			return 0x80000ull;
		case 0x05u:
			return 0x78000000ull;
		default:
			return 0;
		}
	}

	uint64_t ToggleUiChatFilterRow(uint64_t Mask, uint64_t RowBits, bool bOn)
	{
		return bOn ? (Mask | RowBits) : (Mask & ~RowBits);
	}

	EUiChatFilterRowState FindUiChatFilterRowState(uint64_t Mask, uint64_t RowBits)
	{
		const uint64_t Set = Mask & RowBits;
		if (Set == 0)
		{
			return EUiChatFilterRowState::Off;
		}
		return Set == RowBits ? EUiChatFilterRowState::On : EUiChatFilterRowState::Partial;
	}

	void SetUiChatRestingOpacity(FUiChatOpacity& Opacity, float Resting)
	{
		Opacity.Resting = Resting;
		if (Opacity.Active < Resting)
		{
			Opacity.Active = Resting;
		}
	}

	void SetUiChatActiveOpacity(FUiChatOpacity& Opacity, float Active)
	{
		Opacity.Active = Active;
		if (Active < Opacity.Resting)
		{
			Opacity.Resting = Active;
		}
	}

	FUiSavedChatOpacity FindUiChatOpacity(const FPlayerDescriptionGameplayOptions& Options)
	{
		FUiSavedChatOpacity Saved;
		const auto Read = [&Options](uint32_t Name, std::optional<float>& OutValue)
		{
			const FProperty* Entry = FindEntry(Options.Properties.Entries, Name);
			if (const float* Value = Entry ? std::get_if<float>(&Entry->Value) : nullptr)
			{
				OutValue = *Value;
			}
		};
		Read(GlobalChatRestingOpacity, Saved.Resting);
		Read(GlobalChatActiveOpacity, Saved.Active);
		return Saved;
	}

	bool SetUiChatOpacity(FPlayerDescriptionGameplayOptions& Options, float Resting, float Active)
	{
		// Top-level properties are keyed by their own name, as the per-window array is.
		const bool bResting = StoreField(Options.Properties, GlobalChatRestingOpacity, Resting);
		const bool bActive = StoreField(Options.Properties, GlobalChatActiveOpacity, Active);
		return bResting || bActive;
	}

	FUiChatOpacity ApplyUiChatOpacity(const FUiChatOpacity& BuiltIn, const FUiSavedChatOpacity& Saved)
	{
		FUiChatOpacity Opacity = BuiltIn;
		if (Saved.Resting)
		{
			SetUiChatRestingOpacity(Opacity, *Saved.Resting);
		}
		if (Saved.Active)
		{
			SetUiChatActiveOpacity(Opacity, *Saved.Active);
		}
		return Opacity;
	}

	// Removes a stored field; true when there was one.
	static bool RemoveField(FProperties& Fields, uint32_t Name)
	{
		const auto Found = std::find_if(Fields.Entries.begin(), Fields.Entries.end(),
			[Name](const FProperty& Entry) { return Entry.Name == Name; });
		if (Found == Fields.Entries.end())
		{
			return false;
		}
		Fields.Entries.erase(Found);
		return true;
	}

	bool CopyUiChatOptions(FPlayerDescriptionGameplayOptions& Options, const FPlayerDescriptionGameplayOptions& Source)
	{
		static constexpr uint32_t ChatWindowIds[] = {0x08u, 0x02u, 0x03u, 0x04u, 0x05u};
		bool bChanged = false;
		for (const uint32_t WindowId : ChatWindowIds)
		{
			if (const std::optional<uint64_t> Filter = FindUiWindowOptions(Source, WindowId).ChatTextFilter)
			{
				bChanged |= SetUiWindowChatTextFilter(Options, WindowId, *Filter);
			}
			else if (FProperties* Fields = const_cast<FProperties*>(FindWindowStruct(Options, WindowId)))
			{
				bChanged |= RemoveField(*Fields, WindowChatTextFilter);
			}
		}
		const FUiSavedChatOpacity Opacity = FindUiChatOpacity(Source);
		bChanged |= Opacity.Resting ? StoreField(Options.Properties, GlobalChatRestingOpacity, *Opacity.Resting)
			: RemoveField(Options.Properties, GlobalChatRestingOpacity);
		bChanged |= Opacity.Active ? StoreField(Options.Properties, GlobalChatActiveOpacity, *Opacity.Active)
			: RemoveField(Options.Properties, GlobalChatActiveOpacity);
		return bChanged;
	}

	bool IsUiLocked(const FPlayerDescriptionOptions& Options)
	{
		return (Options.SecondaryOptions & UiLockBit) != 0;
	}

	const std::vector<FUiLayoutFileWindow>& GetUiLayoutFileWindows()
	{
		static const std::vector<FUiLayoutFileWindow> Windows = {
			{"SBOX", 0x1000049Au}, {"CHAT", 0x10000601u}, {"FCH1", 0x10000505u}, {"FCH2", 0x1000050Eu},
			{"FCH3", 0x1000050Fu}, {"FCH4", 0x10000510u}, {"EXAM", 0x100005F7u}, {"VITS", 0x100005FAu},
			{"SVIT", 0x100006D5u}, {"ENVP", 0x100005FDu}, {"PANS", 0x100005FFu}, {"TBAR", 0x10000603u},
			{"INDI", 0x10000611u}, {"PBAR", 0x10000613u}, {"COMB", 0x100006B5u}, {"RADA", 0x100006D2u},
		};
		return Windows;
	}

	static bool IsScanSpace(char Character)
	{
		return Character == ' ' || Character == '\t' || Character == '\n' || Character == '\r' || Character == '\v'
			|| Character == '\f';
	}

	// The C library's "%s X:%d Y: %d W: %d H: %d" over one line: white space in the format matches any amount (none
	// included), each number skips leading white space and takes an optional sign and its digits.
	static bool ScanLayoutLine(std::string_view Line, std::string& OutTag, FUiLayoutFileEntry& OutEntry)
	{
		size_t At = 0;
		const auto SkipSpace = [&]()
		{
			while (At < Line.size() && IsScanSpace(Line[At]))
			{
				++At;
			}
		};
		const auto Literal = [&](std::string_view Expected)
		{
			for (const char Character : Expected)
			{
				if (At >= Line.size() || Line[At] != Character)
				{
					return false;
				}
				++At;
			}
			return true;
		};
		const auto Number = [&](int32_t& OutValue)
		{
			SkipSpace();
			const size_t First = At;
			bool bNegative = false;
			if (At < Line.size() && (Line[At] == '-' || Line[At] == '+'))
			{
				bNegative = Line[At++] == '-';
			}
			const size_t Digits = At;
			int64_t Value = 0;
			while (At < Line.size() && Line[At] >= '0' && Line[At] <= '9')
			{
				Value = std::min<int64_t>(Value * 10 + (Line[At++] - '0'), int64_t{1} << 32);
			}
			if (At == Digits)
			{
				At = First;
				return false;
			}
			OutValue = static_cast<int32_t>(static_cast<uint32_t>(bNegative ? -Value : Value));
			return true;
		};
		SkipSpace();
		const size_t TagStart = At;
		while (At < Line.size() && !IsScanSpace(Line[At]))
		{
			++At;
		}
		if (At == TagStart)
		{
			return false;
		}
		OutTag.assign(Line.substr(TagStart, At - TagStart));
		SkipSpace();
		if (!Literal("X:") || !Number(OutEntry.X))
		{
			return false;
		}
		SkipSpace();
		if (!Literal("Y:") || !Number(OutEntry.Y))
		{
			return false;
		}
		SkipSpace();
		if (!Literal("W:") || !Number(OutEntry.Width))
		{
			return false;
		}
		SkipSpace();
		return Literal("H:") && Number(OutEntry.Height);
	}

	std::vector<FUiLayoutFileEntry> ParseUiLayoutFile(std::string_view Text)
	{
		std::vector<FUiLayoutFileEntry> Entries;
		size_t Start = 0;
		while (Start < Text.size())
		{
			// fgets: up to a line feed (kept) or the buffer's limit.
			size_t End = Start;
			while (End < Text.size() && End - Start < LayoutFileLineLimit)
			{
				if (Text[End++] == '\n')
				{
					break;
				}
			}
			const std::string_view Line = Text.substr(Start, End - Start);
			Start = End;
			std::string Tag;
			FUiLayoutFileEntry Entry;
			if (!ScanLayoutLine(Line, Tag, Entry))
			{
				continue;
			}
			for (const FUiLayoutFileWindow& Window : GetUiLayoutFileWindows())
			{
				if (Tag == "<" + std::string(Window.Tag) + ">")
				{
					Entry.ElementId = Window.ElementId;
					Entries.push_back(Entry);
					break;
				}
			}
		}
		return Entries;
	}

	std::string FormatUiLayoutFile(const std::vector<FUiLayoutFileEntry>& Entries)
	{
		std::string Text;
		for (const FUiLayoutFileWindow& Window : GetUiLayoutFileWindows())
		{
			for (const FUiLayoutFileEntry& Entry : Entries)
			{
				if (Entry.ElementId != Window.ElementId)
				{
					continue;
				}
				char Line[96] = {};
				// The text-mode file writes each line feed as a carriage return and a line feed.
				std::snprintf(Line, sizeof(Line), "<%s> X:%d Y: %d W: %d H: %d\r\n", Window.Tag, Entry.X, Entry.Y,
					Entry.Width, Entry.Height);
				Text += Line;
				break;
			}
		}
		return Text;
	}

	std::vector<FUiGameplayWindow> FindUiGameplayWindows(const FUiPanel& GameplayRoot)
	{
		std::vector<FUiGameplayWindow> Windows;
		const FUiRect Root = GameplayRoot.GetScreenRect();
		for (const FUiPanel::FChild& Child : GameplayRoot.GetChildren(UiGameplayRootKey))
		{
			const std::optional<uint32_t> WindowId = GameplayRoot.FindElementWord(Child.ElementId, UiWindowIdProperty);
			if (!WindowId || *WindowId == 0)
			{
				continue;
			}
			const FUiRect Box{Root.Left + Child.Box.Left, Root.Top + Child.Box.Top, Root.Left + Child.Box.Right,
				Root.Top + Child.Box.Bottom};
			Windows.push_back({Child.ElementId, *WindowId, Box, Child.bVisible, GameplayRoot.GetWindowLimits(Child.ElementId)});
		}
		return Windows;
	}

	FUiWindowPlacement PlaceUiWindow(const FUiGameplayWindow& Window, const FUiWindowOptions& Saved,
		const FUiLayoutFileEntry* LoadedFile)
	{
		FUiWindowPlacement Placement{Window.Box.Left, Window.Box.Top, Window.Box.Right - Window.Box.Left,
			Window.Box.Bottom - Window.Box.Top, Window.bShown};
		if (LoadedFile)
		{
			Placement.Width = LoadedFile->Width;
			Placement.Height = LoadedFile->Height;
			Placement.X = LoadedFile->X;
			Placement.Y = LoadedFile->Y;
		}
		else if (IsUiWindowBoxKept(Window.WindowId))
		{
			if (Saved.X && Saved.Y)
			{
				Placement.X = *Saved.X;
				Placement.Y = *Saved.Y;
			}
			if (Saved.Width && Saved.Height)
			{
				Placement.Width = *Saved.Width;
				Placement.Height = *Saved.Height;
			}
		}
		// Only the windows that keep it read their saved visibility (UpdateFromPlayerModule); the rest keep the default.
		if (Saved.Visibility && IsUiWindowVisibilityKept(Window.WindowId))
		{
			Placement.bShown = *Saved.Visibility != 0;
		}
		return Placement;
	}

	static const FUiLayoutFileEntry* FindUiLayoutFileEntry(const std::vector<FUiLayoutFileEntry>& LoadedFile,
		uint32_t ElementId)
	{
		// A file naming a window twice loads each line in turn; the last one is where the window ends up.
		const FUiLayoutFileEntry* Found = nullptr;
		for (const FUiLayoutFileEntry& Entry : LoadedFile)
		{
			if (Entry.ElementId == ElementId)
			{
				Found = &Entry;
			}
		}
		return Found;
	}

	std::vector<FUiWindowPlacement> PlaceUiGameplayWindows(const std::vector<FUiGameplayWindow>& Windows,
		const FPlayerDescriptionGameplayOptions* Saved, const std::vector<FUiLayoutFileEntry>& LoadedFile,
		bool bFileReplacesSaved)
	{
		std::vector<FUiWindowPlacement> Placements;
		Placements.reserve(Windows.size());
		for (const FUiGameplayWindow& Window : Windows)
		{
			FUiWindowOptions Options = Saved ? FindUiWindowOptions(*Saved, Window.WindowId) : FUiWindowOptions{};
			if (bFileReplacesSaved)
			{
				// UpdateFromPlayerModule skips position and size under the flag; visibility it still reads.
				Options.X.reset();
				Options.Y.reset();
				Options.Width.reset();
				Options.Height.reset();
			}
			Placements.push_back(PlaceUiWindow(Window, Options, FindUiLayoutFileEntry(LoadedFile, Window.ElementId)));
		}
		return Placements;
	}

	bool StoreUiLayoutFile(FPlayerDescriptionGameplayOptions& Options, const std::vector<FUiGameplayWindow>& Windows,
		const std::vector<FUiLayoutFileEntry>& LoadedFile)
	{
		bool bChanged = false;
		for (const FUiLayoutFileEntry& Entry : LoadedFile)
		{
			const auto Window = std::find_if(Windows.begin(), Windows.end(),
				[&Entry](const FUiGameplayWindow& Candidate) { return Candidate.ElementId == Entry.ElementId; });
			// The 3D view's ResizeTo and MoveTo store nothing.
			if (Window == Windows.end() || !IsUiWindowBoxKept(Window->WindowId))
			{
				continue;
			}
			bChanged |= SetUiWindowSize(Options, Window->WindowId, Entry.Width, Entry.Height);
			bChanged |= SetUiWindowPosition(Options, Window->WindowId, Entry.X, Entry.Y);
		}
		return bChanged;
	}

	std::vector<FUiLayoutFileEntry> CaptureUiLayoutFile(const std::vector<FUiGameplayWindow>& Windows,
		const std::vector<FUiWindowPlacement>& Placements)
	{
		std::vector<FUiLayoutFileEntry> Entries;
		for (size_t Index = 0; Index < Windows.size() && Index < Placements.size(); ++Index)
		{
			const FUiWindowPlacement& Placement = Placements[Index];
			Entries.push_back({Windows[Index].ElementId, Placement.X, Placement.Y, Placement.Width, Placement.Height});
		}
		return Entries;
	}

	std::string MakeUiLayoutFileName(std::string_view Name, std::string_view World, std::string_view Character,
		int32_t Width, int32_t Height)
	{
		if (Name == UiAutoLayoutName)
		{
			return "UI-" + std::string(World) + "-" + std::string(Character) + "-" + std::to_string(Width) + "-"
				+ std::to_string(Height) + ".txt";
		}
		if (Name.empty())
		{
			return "UI-Default.txt";
		}
		return std::string(Name) + ".txt";
	}
}

#include "AcRetailUiLayout.h"

#include "AcChatRetailLayout.h"
#include "Algo/Find.h"
#include "AcRetailUiDomain.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

static bool IsSamePlacement(const FAcOriginalViewWindowPlacement& Left, const FAcOriginalViewWindowPlacement& Right)
{
	return Left.ElementId == Right.ElementId && Left.WindowId == Right.WindowId && Left.Box == Right.Box &&
		Left.bShown == Right.bShown;
}

static std::optional<int32_t> ToCoreLimit(const TOptional<int32>& Limit)
{
	return Limit ? std::optional<int32_t>(*Limit) : std::nullopt;
}

bool FAcRetailUiLayout::Update(const FSource& Source, const FIntPoint& InScreen,
	const TArray<FAcOriginalViewWindowPlacement>& Defaults, const FString& Directory, bool bDefaultsChanged)
{
	bLocked = Source.bLocked;
	// The vitals windows show by the option, not by their saved visibility: a change places them again.
	const bool bNewVitals = Source.bSideBySideVitals != bSideBySideVitals;
	bSideBySideVitals = Source.bSideBySideVitals;
	// A PlayerDescription counts whether or not it carries a gameplay options archive: retail reads the automatic layout
	// with each one.
	const bool bNewDescription = Source.bHasDescription &&
		(!bHasOptions || Source.PlayerId != PlayerId || Source.Session != Session ||
			Source.DescriptionRevision != DescriptionRevision);
	const bool bLostDescription = !Source.bHasDescription && bHasOptions;
	const bool bNewScreen = InScreen != Screen;
	const bool bNewNames = Source.World != World || Source.Character != Character;
	const bool bReloadLayout = bNewDescription || bLostDescription || bNewScreen || bNewNames;
	// A screen size change within the session (ui-layout-state.md, Local layout files): the gameplay root re-anchors each
	// window from its layout box for the new size (ui-panels.md, Placing elements), and the windows read the module's
	// boxes again only with the next PlayerDescription. The floating chats (edge modes 0000) keep their current boxes,
	// as placed before the last screen's fit, so a smaller screen in between does not shrink them for the session.
	const bool bScreenChange = bNewScreen && bHasOptions && !bNewDescription && !bLostDescription;
	std::vector<AcCore::FUiLayoutFileEntry> KeptBoxes;
	if (bScreenChange)
	{
		for (const AcCore::FUiLayoutFileEntry& Unfitted : UnfittedBoxes)
		{
			if (Algo::Find(AcRetailUiWindow::FloatingChat, Unfitted.ElementId))
			{
				KeptBoxes.push_back(Unfitted);
			}
		}
	}
	// The module changed within the session: read its options again. A window a file placed, or one moved since,
	// keeps its box (those lines win), as a retail window does until it reads the module again.
	const bool bNewOptions = !bNewDescription && bHasOptions && Source.bHasDescription &&
		Source.OptionsRevision != OptionsRevision;
	OptionsRevision = Source.OptionsRevision;
	if (bNewOptions)
	{
		Options = Source.Saved ? *Source.Saved : AcCore::FPlayerDescriptionGameplayOptions{};
	}
	if (bReloadLayout || bDefaultsChanged)
	{
		Windows.clear();
		for (const FAcOriginalViewWindowPlacement& Default : Defaults)
		{
			Windows.push_back({Default.ElementId, Default.WindowId,
				{Default.Box.Min.X, Default.Box.Min.Y, Default.Box.Max.X, Default.Box.Max.Y}, Default.bShown,
				{ToCoreLimit(Default.Limits.MinWidth), ToCoreLimit(Default.Limits.MaxWidth),
				 ToCoreLimit(Default.Limits.MinHeight), ToCoreLimit(Default.Limits.MaxHeight)}});
		}
	}
	if (!bReloadLayout)
	{
		// New DAT defaults keep the player module and the current layout file's saved boxes.
		return (bNewOptions || bNewVitals || bDefaultsChanged) && Place();
	}
	// A refused import belongs to its old file identity. Never apply its window IDs to a different file's placements.
	PendingFileWindows.Reset();
	const bool bResetChatBox = (bLostDescription || bNewDescription) &&
		(MainChatDisplayBox.IsSet() || IsMainChatExpanded());
	if (bResetChatBox)
	{
		ClearMainChatSizeBox();
	}
	PlayerId = Source.PlayerId;
	Session = Source.Session;
	DescriptionRevision = Source.DescriptionRevision;
	World = Source.World;
	Character = Source.Character;
	Screen = InScreen;
	if (bLostDescription || bNewDescription)
	{
		bScreenRelaid = false;
	}
	if (bLostDescription)
	{
		bHasOptions = false;
		bAutoFileOpened = false;
		Options = {};
		ChatOpacity = {};
		LoadedFile.clear();
	}
	if (bNewDescription)
	{
		// The module as the server keeps it (empty without an archive); boxes a layout file loads are stored over it.
		Options = Source.Saved ? *Source.Saved : AcCore::FPlayerDescriptionGameplayOptions{};
		// The chat windows read the global opacities here only, not when the options change within the session.
		ChatOpacity = AcCore::FindUiChatOpacity(Options);
		bHasOptions = true;
		bAutoFileOpened = false;
		LoadedFile.clear();
		++DescriptionLoads;
	}
	else if (bNewScreen)
	{
		// Another screen size has a file of its own: the last size's lines no longer apply (their boxes stay stored in
		// the options, where they were written).
		bAutoFileOpened = false;
		bScreenRelaid = bScreenRelaid || bScreenChange;
		LoadedFile = MoveTemp(KeptBoxes);
	}
	std::vector<AcCore::FUiLayoutFileEntry> AutoFile;
	if (bHasOptions && ReadFile(MakeFilePath(FString(AcCore::UiAutoLayoutName.data()), Directory), AutoFile))
	{
		// The automatic layout loads with the PlayerDescription and again after a screen size change. Once it opens,
		// no window reads its saved position or size (the player system's +0x240 flag); its boxes are stored in the
		// options as the windows' own ResizeTo and MoveTo store them. Its lines come after any kept box, so they win.
		AcCore::StoreUiLayoutFile(Options, Windows, AutoFile);
		RememberFileWindows(AutoFile);
		LoadedFile.insert(LoadedFile.end(), AutoFile.begin(), AutoFile.end());
		bAutoFileOpened = true;
	}
	return Place() || bResetChatBox;
}

bool FAcRetailUiLayout::SaveFile(const FString& Name, const FString& Directory) const
{
	const FString Path = MakeFilePath(Name, Directory);
	if (Path.IsEmpty() || Windows.empty())
	{
		return false;
	}
	std::vector<AcCore::FUiWindowPlacement> Boxes;
	for (const FAcOriginalViewWindowPlacement& Placement : Placements)
	{
		const FIntRect Box = GetDisplayedBox(Placement);
		Boxes.push_back({Box.Min.X, Box.Min.Y, Box.Width(), Box.Height(), Placement.bShown});
	}
	const std::string Text = AcCore::FormatUiLayoutFile(AcCore::CaptureUiLayoutFile(Windows, Boxes));
	return FFileHelper::SaveStringToFile(FString(ANSI_TO_TCHAR(Text.c_str())), *Path,
		FFileHelper::EEncodingOptions::ForceAnsi);
}

bool FAcRetailUiLayout::LoadFile(const FString& Name, const FString& Directory)
{
	std::vector<AcCore::FUiLayoutFileEntry> File;
	if (Windows.empty() || !ReadFile(MakeFilePath(Name, Directory), File))
	{
		return false;
	}
	// The named file's lines move and resize the windows it names; the others stay where they are (a later line for a
	// window wins over an earlier one).
	AcCore::StoreUiLayoutFile(Options, Windows, File);
	LoadedFile.insert(LoadedFile.end(), File.begin(), File.end());
	RememberFileWindows(File);
	Place();
	return true;
}

void FAcRetailUiLayout::RememberFileWindows(const std::vector<AcCore::FUiLayoutFileEntry>& Entries)
{
	for (const AcCore::FUiLayoutFileEntry& Entry : Entries)
	{
		if (Entry.ElementId == AcRetailUiWindow::MainChat)
		{
			ClearMainChatSizeBox();
		}
		// The 3D view's ResizeTo and MoveTo write nothing to the player module (#7145).
		if (Entry.ElementId != AcRetailUiWindow::SmartBox)
		{
			PendingFileWindows.AddUnique(Entry.ElementId);
		}
	}
}

TArray<FAcOriginalViewWindowPlacement> FAcRetailUiLayout::GetPendingFilePlacements() const
{
	// Read the placed boxes rather than the file's raw numbers: stock's window bounds and any later move still apply.
	return Placements.FilterByPredicate([this](const FAcOriginalViewWindowPlacement& Placement)
	{
		return Placement.WindowId != 0u && PendingFileWindows.Contains(Placement.ElementId);
	});
}

uint32 FAcRetailUiLayout::MoveWindow(uint32 ElementId, int32 X, int32 Y)
{
	const FAcOriginalViewWindowPlacement* Placed = Placements.FindByPredicate(
		[ElementId](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == ElementId; });
	if (!Placed || Placed->WindowId == 0u)
	{
		return 0u;
	}
	const uint32 WindowId = Placed->WindowId;
	// The move wins over the saved and loaded boxes, as the window's own MoveTo does (the last line for a window wins). A
	// move changes only the position: the size stays as placed, before any fit to a smaller screen.
	const int32 Index = static_cast<int32>(Placed - Placements.GetData());
	const bool bHasUnfitted = Index < static_cast<int32>(UnfittedBoxes.size());
	LoadedFile.push_back({ElementId, X, Y, bHasUnfitted ? UnfittedBoxes[Index].Width : Placed->Box.Width(),
		bHasUnfitted ? UnfittedBoxes[Index].Height : Placed->Box.Height()});
	if (AcCore::IsUiWindowBoxKept(WindowId))
	{
		AcCore::SetUiWindowPosition(Options, WindowId, X, Y);
	}
	if (ElementId == AcRetailUiWindow::MainChat && MainChatDisplayBox)
	{
		const int32 Height = MainChatDisplayBox->Height();
		MainChatDisplayBox->Min.Y = Y;
		MainChatDisplayBox->Max.Y = Y + Height;
		if (MainChatRestoreBox)
		{
			// Keep the ordinary height, but restore it at the position the player just stored.
			const int32 RestoredHeight = MainChatRestoreBox->Height();
			MainChatRestoreBox->Min.Y = Y;
			MainChatRestoreBox->Max.Y = Y + RestoredHeight;
		}
	}
	Place();
	return WindowId;
}

uint32 FAcRetailUiLayout::ResizeWindow(uint32 ElementId, const FIntRect& Box)
{
	const FAcOriginalViewWindowPlacement* Placed = Placements.FindByPredicate(
		[ElementId](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == ElementId; });
	if (!Placed || Placed->WindowId == 0u || Box.Width() <= 0 || Box.Height() <= 0)
	{
		return 0u;
	}
	const uint32 WindowId = Placed->WindowId;
	// The resize wins over the saved and loaded boxes, as the window's own ResizeTo and MoveTo do.
	LoadedFile.push_back({ElementId, Box.Min.X, Box.Min.Y, Box.Width(), Box.Height()});
	// The 3D view's ResizeTo writes nothing to the player module: the next PlayerDescription or screen size returns its
	// layout box, unless a layout file holds another (#7145).
	if (ElementId != AcRetailUiWindow::SmartBox)
	{
		AcCore::SetUiWindowSize(Options, WindowId, Box.Width(), Box.Height());
		AcCore::SetUiWindowPosition(Options, WindowId, Box.Min.X, Box.Min.Y);
	}
	if (ElementId == AcRetailUiWindow::MainChat)
	{
		ClearMainChatSizeBox();
	}
	Place();
	return WindowId;
}

bool FAcRetailUiLayout::ToggleMainChatSizeBox(const FAcRetailWindowLimits& Limits)
{
	const FAcOriginalViewWindowPlacement* Placed = Placements.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == AcRetailUiWindow::MainChat; });
	if (!Placed || Screen.Y <= 0 || Placed->Box.Height() <= 0)
	{
		return false;
	}
	const FIntRect Box = AcChatRetail::ToggleMaximizeBox(GetDisplayedBox(*Placed), Screen.Y, Limits, MainChatRestoreBox);
	const int32 MinimumHeight = FMath::Clamp(Limits.MinHeight.Get(1), 1, Screen.Y);
	const int32 MaximumHeight = FMath::Clamp(Limits.MaxHeight.Get(Screen.Y), MinimumHeight, Screen.Y);
	const int32 Height = FMath::Clamp(Box.Height(), MinimumHeight, MaximumHeight);
	const int32 Top = FMath::Clamp(Box.Min.Y, 0, Screen.Y - Height);
	MainChatDisplayBox = FIntRect(Box.Min.X, Top, Box.Max.X, Top + Height);
	if (!IsMainChatExpanded() && *MainChatDisplayBox == Placed->Box)
	{
		MainChatDisplayBox.Reset();
	}
	return true;
}

void FAcRetailUiLayout::ClearMainChatSizeBox()
{
	MainChatDisplayBox.Reset();
	MainChatRestoreBox.Reset();
}

FIntRect FAcRetailUiLayout::GetDisplayedBox(const FAcOriginalViewWindowPlacement& Placement) const
{
	FIntRect Box = Placement.Box;
	if (Placement.ElementId == AcRetailUiWindow::MainChat && MainChatDisplayBox && Screen.Y > 0)
	{
		// The size box owns only the vertical span. Horizontal edits still come from the ordinary layout.
		const int32 Height = FMath::Min(MainChatDisplayBox->Height(), Screen.Y);
		Box.Min.Y = FMath::Clamp(MainChatDisplayBox->Min.Y, 0, Screen.Y - Height);
		Box.Max.Y = Box.Min.Y + Height;
	}
	return Box;
}

FString FAcRetailUiLayout::MakeFilePath(const FString& Name, const FString& Directory) const
{
	const std::string FileName = AcCore::MakeUiLayoutFileName(TCHAR_TO_ANSI(*Name), World, Character, Screen.X, Screen.Y);
	if (Name == ANSI_TO_TCHAR(AcCore::UiAutoLayoutName.data()) && (World.empty() || Character.empty()))
	{
		// The automatic layout is named for the world and the character; until both are known there is none.
		return FString();
	}
	return FPaths::Combine(Directory, FString(ANSI_TO_TCHAR(FileName.c_str())));
}

bool FAcRetailUiLayout::ReadFile(const FString& Path, std::vector<AcCore::FUiLayoutFileEntry>& OutEntries) const
{
	FString Text;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path))
	{
		return false;
	}
	OutEntries = AcCore::ParseUiLayoutFile(std::string(TCHAR_TO_ANSI(*Text)));
	return true;
}

static int32 FitWindowSpan(int32 Size, int32 DefaultSize, int32 Available,
	const std::optional<int32_t>& MinimumSize, const std::optional<int32_t>& MaximumSize)
{
	const int32 Minimum = FMath::Max(1, MinimumSize.value_or(1));
	const int32 Maximum = FMath::Max(Minimum, FMath::Min(Available, MaximumSize.value_or(Available)));
	return FMath::Clamp(Size > 0 ? Size : DefaultSize, Minimum, Maximum);
}

bool FAcRetailUiLayout::Place()
{
	const std::vector<AcCore::FUiWindowPlacement> Boxes =
		AcCore::PlaceUiGameplayWindows(Windows, bHasOptions ? &Options : nullptr, LoadedFile, bAutoFileOpened || bScreenRelaid);
	TArray<FAcOriginalViewWindowPlacement> Next;
	UnfittedBoxes.clear();
	SmartBoxFrameBox = FIntRect(0, 0, 0, 0);
	SmartBoxLayoutBox = FIntRect(0, 0, 0, 0);
	for (size_t Index = 0; Index < Windows.size() && Index < Boxes.size(); ++Index)
	{
		const AcCore::FUiWindowPlacement& Box = Boxes[Index];
		const AcCore::FUiGameplayWindow& Window = Windows[Index];
		const uint32 ElementId = Window.ElementId;
		FIntPoint Position(Box.X, Box.Y);
		FIntPoint Size(Box.Width, Box.Height);
		UnfittedBoxes.push_back({ElementId, Box.X, Box.Y, Box.Width > 0 ? Box.Width : Window.Box.Right - Window.Box.Left,
			Box.Height > 0 ? Box.Height : Window.Box.Bottom - Window.Box.Top});
		std::optional<int32_t> MaxWidth = Window.Limits.MaxWidth;
		std::optional<int32_t> MaxHeight = Window.Limits.MaxHeight;
		if (ElementId == AcRetailUiWindow::SmartBox)
		{
			// The 3D view fills the screen. Its DAT maximum (3000 pixels, enough for the screens of its day) does not
			// stop it short of a wider one, as an ultrawide fullscreen viewport is (#7091).
			MaxWidth = MaxWidth ? std::optional<int32_t>(FMath::Max(*MaxWidth, Screen.X)) : MaxWidth;
			MaxHeight = MaxHeight ? std::optional<int32_t>(FMath::Max(*MaxHeight, Screen.Y)) : MaxHeight;
		}
		if (ElementId == AcRetailUiWindow::SmartBox && Box.bShown)
		{
			// Leave room for arithmetic in the DAT anchor calculations even with extreme saved values.
			constexpr int32 CoordinateLimit = MAX_int32 / 4;
			const FIntPoint FramePosition(FMath::Clamp(Position.X, -CoordinateLimit, CoordinateLimit),
				FMath::Clamp(Position.Y, -CoordinateLimit, CoordinateLimit));
			const FIntPoint FrameSize(
				FitWindowSpan(Size.X, Window.Box.Right - Window.Box.Left, CoordinateLimit, Window.Limits.MinWidth, MaxWidth),
				FitWindowSpan(Size.Y, Window.Box.Bottom - Window.Box.Top, CoordinateLimit, Window.Limits.MinHeight, MaxHeight));
			SmartBoxLayoutBox = FIntRect(FramePosition, FramePosition + FrameSize);
			SmartBoxFrameBox = SmartBoxLayoutBox;
		}
		// A restore can use pixels saved at a larger resolution. Fit the displayed box to this
		// viewport without changing the saved coordinates on an ordinary viewport resize.
		if (Screen.X > 0 && Screen.Y > 0)
		{
			Size.X = FitWindowSpan(Size.X, Window.Box.Right - Window.Box.Left, Screen.X, Window.Limits.MinWidth, MaxWidth);
			Size.Y = FitWindowSpan(Size.Y, Window.Box.Bottom - Window.Box.Top, Screen.Y, Window.Limits.MinHeight, MaxHeight);
			Position.X = FMath::Clamp(Position.X, 0, FMath::Max(0, Screen.X - Size.X));
			Position.Y = FMath::Clamp(Position.Y, 0, FMath::Max(0, Screen.Y - Size.Y));
			if (ElementId == AcRetailUiWindow::SmartBox && Box.bShown)
			{
				// Stock leaves a saved 3D view larger than the screen running off its right and bottom. Original View
				// fits it like any window, so every resize bar can be reached and a drag starts from the box it shows.
				SmartBoxFrameBox = FIntRect(Position, Position + Size);
			}
		}
		bool bShown = Box.bShown;
		// Each vitals window's reader shows it by player option 19 and never reads its saved visibility: exactly one of
		// the two shows (re/wire/ui-vitals.md).
		if (ElementId == AcRetailUiWindow::StackedVitals || ElementId == AcRetailUiWindow::SideBySideVitals)
		{
			bShown = (ElementId == AcRetailUiWindow::SideBySideVitals) == bSideBySideVitals;
		}
		Next.Add({ElementId, Window.WindowId, FIntRect(Position, Position + Size), bShown});
	}
	bool bChanged = Next.Num() != Placements.Num();
	for (int32 Index = 0; !bChanged && Index < Next.Num(); ++Index)
	{
		bChanged = !IsSamePlacement(Next[Index], Placements[Index]);
	}
	Placements = MoveTemp(Next);
	if (bChanged)
	{
		++Revision;
	}
	return bChanged;
}

FAcRetailUiCommand AcParseRetailUiCommand(const FString& Text)
{
	FAcRetailUiCommand Command;
	const FString Line = Text.TrimStartAndEnd();
	// The verb follows the prefix at once ("/lockui"); "/ lockui" is not a command.
	if ((!Line.StartsWith(TEXT("@")) && !Line.StartsWith(TEXT("/"))) || Line.Len() < 2 || FChar::IsWhitespace(Line[1]))
	{
		return Command;
	}
	TArray<FString> Words;
	Line.RightChop(1).ParseIntoArrayWS(Words);
	if (Words.IsEmpty())
	{
		return Command;
	}
	const FString Verb = Words[0].ToLower();
	const int32 ArgumentCount = Words.Num() - 1;
	if (Verb == TEXT("saveautoui") || Verb == TEXT("loadautoui") || Verb == TEXT("lockui"))
	{
		// These take no arguments at all.
		if (ArgumentCount > 0)
		{
			Command.Kind = EAcRetailUiCommand::Refused;
			Command.Usage = FString::Printf(TEXT("Please use @help %s for proper usage."), *Verb);
		}
		else if (Verb == TEXT("lockui"))
		{
			Command.Kind = EAcRetailUiCommand::ToggleLock;
		}
		else
		{
			Command.Kind = Verb == TEXT("saveautoui") ? EAcRetailUiCommand::SaveLayout : EAcRetailUiCommand::LoadLayout;
			Command.FileName = TEXT("#auto");
		}
	}
	else if (Verb == TEXT("saveui") || Verb == TEXT("loadui"))
	{
		// One name at most, of at most 15 characters (retail refuses 16).
		constexpr int32 MaxFileNameLength = 15;
		if (ArgumentCount > 1)
		{
			Command.Kind = EAcRetailUiCommand::Refused;
			Command.Usage = FString::Printf(TEXT("Please use @help %s for proper usage."), *Verb);
		}
		else if (ArgumentCount == 1 && Words[1].Len() > MaxFileNameLength)
		{
			Command.Kind = EAcRetailUiCommand::Refused;
			Command.Usage = TEXT("The file name must be 16 characters or less.");
		}
		else
		{
			Command.Kind = Verb == TEXT("saveui") ? EAcRetailUiCommand::SaveLayout : EAcRetailUiCommand::LoadLayout;
			Command.FileName = ArgumentCount == 1 ? Words[1] : FString();
		}
	}
	return Command;
}

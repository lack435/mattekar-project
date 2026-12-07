// The dungeon atlas (AcDungeonAtlas.h) and its console command, ac.DungeonAtlas. A stop teleports the
// character there (an @teleloc through the action mailbox, as chat does), so the game streams the real
// dungeon around it; the stop's family stays in an overlay at the top of the game viewport until the next.
#include "AcDungeonAtlas.h"

#if WITH_EDITOR
#include "AcBridgeSubsystem.h"
#include "AcEnvCellPatch.h"
#include "AcPresentationFrameDomain.h"
#include "AcTeleportGate.h"
#include "AcWorldStreamer.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DrawDebugHelpers.h"
#include "GameFramework/Actor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
struct FAtlas
{
	TArray<AcDungeonAtlas::FStop> Stops;
	FString Report;
	FString ReviewFile;
	FDateTime ReviewLoaded{0};
	int32 Current = INDEX_NONE;
	int32 Generation = 0;
	FDateTime Loaded{0};
	/** The overlay showing the current stop, and the viewport it is on, which owns it (it goes with Play). */
	TWeakPtr<SWidget> Overlay;
	TWeakPtr<STextBlock> Text;
	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	/** Watches the last visit's arrival, and what it found when the character landed somewhere else. */
	FTSTicker::FDelegateHandle Arrival;
	FString ArrivalNote;
};
}

static FAtlas GAtlas;
static TAutoConsoleVariable<int32> CVarAtlasHighlight(TEXT("ac.DungeonAtlas.Highlight"), 1,
	TEXT("Outline the visited Dungeon Atlas cell in cyan (0 off, 1 on)."));
static TAutoConsoleVariable<int32> CVarAtlasFastTravel(TEXT("ac.DungeonAtlas.FastTravel"), 1,
	TEXT("Show a Dungeon Atlas stop as soon as it has streamed: no portal space, no minimum hold, and the client's ")
	TEXT("own portal timers cut so the character can act at once (0 off, 1 on)."));
static FTSTicker::FDelegateHandle AtlasHighlightTick;

/** Keep the outline of each surface, dropping shared edges inside one plane (including triangle diagonals).
 * Quantize only the edge key: adjacent patches reconstruct the same point in different plane frames. */
static TArray<TPair<FVector, FVector>> AtlasCellEdges(const FAcEnvCell& Cell)
{
	struct FEdge
	{
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
		bool bCoplanar = false;
	};
	TMap<TPair<FIntVector, FIntVector>, FEdge> Edges;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Outline.Num() < 3) { continue; }
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Across = FVector::CrossProduct(Patch.Normal, Along);
		const auto LocalPoint = [&](const FVector2D& Point)
		{
			return (Patch.Normal * Patch.Distance + Along * Point.X + Across * Point.Y) * FVector(100, -100, 100);
		};
		FVector Start = LocalPoint(Patch.Outline.Last());
		for (const FVector2D& Point : Patch.Outline)
		{
			const FVector End = LocalPoint(Point);
			const auto Millimetres = [](const FVector& Cm)
			{
				return FIntVector(FMath::RoundToInt(Cm.X * 10), FMath::RoundToInt(Cm.Y * 10), FMath::RoundToInt(Cm.Z * 10));
			};
			const FIntVector A = Millimetres(Start);
			const FIntVector B = Millimetres(End);
			const bool bForward = A.X != B.X ? A.X < B.X : A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z;
			const TPair<FIntVector, FIntVector> Key(bForward ? A : B, bForward ? B : A);
			if (FEdge* Existing = Edges.Find(Key))
			{
				Existing->bCoplanar = FVector::DotProduct(Existing->Normal, Patch.Normal) > 0.9999;
			}
			else
			{
				Edges.Add(Key, FEdge{Start, End, Patch.Normal});
			}
			Start = End;
		}
	}
	TArray<TPair<FVector, FVector>> Result;
	for (const auto& [Key, Edge] : Edges)
	{
		if (!Edge.bCoplanar) { Result.Emplace(Edge.Start, Edge.End); }
	}
	return Result;
}

static void HighlightStop(UWorld& World, uint32 CellId)
{
	FTSTicker::GetCoreTicker().RemoveTicker(AtlasHighlightTick);
	AtlasHighlightTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[WeakWorld = TWeakObjectPtr<UWorld>(&World), CellId, Edges = TArray<TPair<FVector, FVector>>(), bRead = false](float) mutable
		{
			UWorld* Active = WeakWorld.Get();
			if (!Active || Active->bIsTearingDown) { return false; }
			if (!CVarAtlasHighlight.GetValueOnGameThread()) { return true; }
			const UAcBridgeSubsystem* Bridge = Active->GetSubsystem<UAcBridgeSubsystem>();
			const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
			const AActor* Shell = Streamer ? Streamer->FindEnvCellShellActor(CellId) : nullptr;
			if (!Shell) { return true; }
			if (!bRead)
			{
				if (const FAcEnvCell* Cell = Streamer->FindEnvCellData(CellId))
				{
					Edges = AtlasCellEdges(*Cell);
					bRead = true;
				}
			}
			const FTransform& Frame = Shell->GetActorTransform();
			for (const auto& [Start, End] : Edges)
			{
				DrawDebugLine(Active, Frame.TransformPosition(Start), Frame.TransformPosition(End),
					FColor::Cyan, false, 0.0f, SDPG_Foreground, 1.5f);
			}
			return true;
		}));
}
/** A visit that has not moved the character by then is left alone (the portal hold is far shorter). */
static constexpr double AtlasArrivalSeconds = 30.0;

FString AcDungeonAtlas::GetAtlasPath()
{
	return FPaths::ProjectSavedDir() / TEXT("DungeonAtlas") / TEXT("atlas.json");
}

static FString ReadString(const FJsonObject& Object, const TCHAR* Field)
{
	FString Value;
	Object.TryGetStringField(Field, Value);
	return Value;
}

static int32 ReadInt(const FJsonObject& Object, const TCHAR* Field)
{
	int32 Value = 0;
	Object.TryGetNumberField(Field, Value);
	return Value;
}

bool AcDungeonAtlas::Load(FString& OutError)
{
	const FString Path = GetAtlasPath();
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root)
	{
		OutError = FString::Printf(TEXT("No atlas at %s: build the stops first."), *Path);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Root->TryGetArrayField(TEXT("stops"), Values))
	{
		OutError = TEXT("The atlas file has no stops; build them again.");
		return false;
	}
	TArray<FStop> Stops;
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject> Object = Value->AsObject();
		const TArray<TSharedPtr<FJsonValue>>* Position = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Rotation = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
		FStop Stop;
		if (!Object || !Object->TryGetStringField(TEXT("cell"), Stop.Cell) ||
			!Object->TryGetArrayField(TEXT("position"), Position) || Position->Num() != 3 ||
			!Object->TryGetArrayField(TEXT("rotation"), Rotation) || Rotation->Num() != 4 ||
			!Object->TryGetArrayField(TEXT("lines"), Lines))
		{
			OutError = TEXT("The atlas file is malformed; build the stops again.");
			return false;
		}
		Stop.Position = FVector((*Position)[0]->AsNumber(), (*Position)[1]->AsNumber(), (*Position)[2]->AsNumber());
		// Stored as w x y z, as @teleloc takes it.
		Stop.Rotation = FQuat((*Rotation)[1]->AsNumber(), (*Rotation)[2]->AsNumber(), (*Rotation)[3]->AsNumber(), (*Rotation)[0]->AsNumber());
		for (const TSharedPtr<FJsonValue>& Line : *Lines) { Stop.Lines.Add(Line->AsString()); }
		Stop.StandCell = ReadString(*Object, TEXT("stand_cell"));
		if (Stop.StandCell.IsEmpty()) { Stop.StandCell = Stop.Cell; }
		Stop.Outcome = ReadString(*Object, TEXT("outcome"));
		Stop.Lighting = ReadString(*Object, TEXT("lighting"));
		Stop.Review = ReadString(*Object, TEXT("review"));
		Stop.ProbeKey = ReadString(*Object, TEXT("probe_key"));
		Stop.ReviewOutcome = ReadString(*Object, TEXT("review_outcome"));
		Stop.Shape = ReadString(*Object, TEXT("shape"));
		Stop.Scope = ReadString(*Object, TEXT("scope"));
		Stop.Drawn = ReadString(*Object, TEXT("drawn"));
		Stop.Kits = ReadString(*Object, TEXT("kits"));
		Stop.Cells = ReadInt(*Object, TEXT("cells"));
		Stop.Landblocks = ReadInt(*Object, TEXT("landblocks"));
		Stop.ContextCells = ReadInt(*Object, TEXT("context_cells"));
		Stops.Add(MoveTemp(Stop));
	}
	HideOverlay();
	FTSTicker::GetCoreTicker().RemoveTicker(AtlasHighlightTick);
	GAtlas.Stops = MoveTemp(Stops);
	GAtlas.Report = ReadString(*Root, TEXT("report"));
	GAtlas.ReviewFile = ReadString(*Root, TEXT("review_file"));
	GAtlas.Current = INDEX_NONE;
	++GAtlas.Generation;
	GAtlas.Loaded = IFileManager::Get().GetTimeStamp(*Path);
	return !HasReviewSource() || RefreshReviews(OutError);
}

bool AcDungeonAtlas::LoadIfChanged(FString& OutError)
{
	if (GAtlas.Generation > 0 && IFileManager::Get().GetTimeStamp(*GetAtlasPath()) == GAtlas.Loaded)
	{
		return !HasReviewSource() || IFileManager::Get().GetTimeStamp(*GAtlas.ReviewFile) == GAtlas.ReviewLoaded
			|| RefreshReviews(OutError);
	}
	return Load(OutError);
}

int32 AcDungeonAtlas::GetStopCount()
{
	return GAtlas.Stops.Num();
}

const AcDungeonAtlas::FStop* AcDungeonAtlas::FindStop(int32 Index)
{
	return GAtlas.Stops.IsValidIndex(Index) ? &GAtlas.Stops[Index] : nullptr;
}

int32 AcDungeonAtlas::GetGeneration()
{
	return GAtlas.Generation;
}

int32 AcDungeonAtlas::GetCurrent()
{
	return GAtlas.Current;
}

const FString& AcDungeonAtlas::GetReport()
{
	return GAtlas.Report;
}

/** The current stop's lines, top centre over the game viewport, until the next stop or HideOverlay. */
static void ShowOverlay(UWorld& World, const AcDungeonAtlas::FStop& Stop)
{
	UGameViewportClient* Viewport = World.GetGameViewport();
	if (!Viewport)
	{
		return;
	}
	TSharedPtr<STextBlock> Text = GAtlas.Text.Pin();
	if (!Text || !GAtlas.Overlay.IsValid() || GAtlas.OverlayViewport.Get() != Viewport)
	{
		const TSharedRef<SWidget> Overlay = SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Top)
			.Padding(FMargin(0.0f, 72.0f, 0.0f, 0.0f))
			.Visibility(EVisibility::HitTestInvisible)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
				.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.6f))
				.Padding(FMargin(14.0f, 8.0f))
				[
					SAssignNew(Text, STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 13))
					.ColorAndOpacity(FLinearColor(1.0f, 0.9f, 0.68f))
				]
			];
		Viewport->AddViewportWidgetContent(Overlay, 100);
		GAtlas.Overlay = Overlay;
		GAtlas.Text = Text;
		GAtlas.OverlayViewport = Viewport;
	}
	FString Lines = FString::Join(Stop.Lines, LINE_TERMINATOR);
	if (!GAtlas.ArrivalNote.IsEmpty()) { Lines += LINE_TERMINATOR + GAtlas.ArrivalNote; }
	Text->SetText(FText::FromString(Lines));
}

const FString& AcDungeonAtlas::GetArrivalNote()
{
	return GAtlas.ArrivalNote;
}

bool AcDungeonAtlas::HasReviewSource()
{
	return !GAtlas.ReviewFile.IsEmpty();
}

bool AcDungeonAtlas::RefreshReviews(FString& OutError)
{
	const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*GAtlas.ReviewFile);
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Contexts = nullptr;
	if (IFileManager::Get().FileExists(*GAtlas.ReviewFile))
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *GAtlas.ReviewFile) ||
			!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root ||
			!Root->TryGetObjectField(TEXT("contexts"), Contexts))
		{
			OutError = TEXT("Could not read the set's review marks.");
			return false;
		}
	}
	for (FStop& Stop : GAtlas.Stops)
	{
		FString Review;
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		if (Contexts && (*Contexts)->TryGetObjectField(Stop.ProbeKey, Entry))
		{
			Review = ReadString(**Entry, TEXT("review"));
			if (!Review.IsEmpty() && ReadString(**Entry, TEXT("outcome")) != Stop.ReviewOutcome)
			{
				Review = TEXT("changed since approval");
			}
			else if (Review.IsEmpty())
			{
				TArray<FString> Stages;
				if ((*Entry)->TryGetStringArrayField(TEXT("agent"), Stages) && !Stages.IsEmpty())
				{
					Review = TEXT("agent ") + FString::Join(Stages, TEXT(", "));
				}
			}
		}
		if (Stop.Review == Review) { continue; }
		Stop.Review = MoveTemp(Review);
		Stop.Lines.RemoveAll([](const FString& Line) { return Line.StartsWith(TEXT("Review: ")); });
		if (!Stop.Review.IsEmpty()) { Stop.Lines.Add(TEXT("Review: ") + Stop.Review); }
	}
	if (UGameViewportClient* Viewport = GAtlas.OverlayViewport.Get(); Viewport && Viewport->GetWorld() && GAtlas.Stops.IsValidIndex(GAtlas.Current))
	{
		ShowOverlay(*Viewport->GetWorld(), GAtlas.Stops[GAtlas.Current]);
	}
	GAtlas.ReviewLoaded = Stamp;
	return true;
}

/** The full id of the cell the player stands in, from the presentation frame; false while it is not known. */
static bool ReadPlayerCell(UWorld* World, uint32& OutCell)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcPresentationFrameDomain* Presentation = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Presentation ? Presentation->GetPresentationFrame() : nullptr;
	if (!Frame || !Frame->bHavePlayerLandblock)
	{
		return false;
	}
	OutCell = (Frame->PlayerLandblock << 16) | (Frame->PlayerCellId & 0xFFFFu);
	return true;
}

/**
 * After a visit, watch where the character lands. The client can refuse a stand point (a cell it does not
 * place a character in) and put the character in the cell below or beside; say so on the overlay.
 */
static void WatchArrival(UWorld& World, int32 Index, bool bHaveStart, uint32 Start)
{
	FTSTicker::GetCoreTicker().RemoveTicker(GAtlas.Arrival);
	GAtlas.ArrivalNote.Reset();
	const uint32 Target = static_cast<uint32>(FCString::Strtoui64(*GAtlas.Stops[Index].StandCell, nullptr, 16));
	if (!bHaveStart || Start == Target)
	{
		return;
	}
	const double Deadline = FPlatformTime::Seconds() + AtlasArrivalSeconds;
	TWeakObjectPtr<UWorld> WeakWorld(&World);
	GAtlas.Arrival = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[WeakWorld, Index, Start, Target, Deadline](float)
		{
			UWorld* Current = WeakWorld.Get();
			if (!Current || GAtlas.Current != Index || !GAtlas.Stops.IsValidIndex(Index))
			{
				return false;
			}
			uint32 Cell = 0;
			if (!ReadPlayerCell(Current, Cell) || Cell == Start)
			{
				return FPlatformTime::Seconds() < Deadline;
			}
			if (Cell != Target)
			{
				GAtlas.ArrivalNote = FString::Printf(TEXT("Landed in 0x%08X, not 0x%08X: the client did not place the ")
					TEXT("character there, so look toward the stop from here."), Cell, Target);
				// The panel reads the note; the label shows it only if it is still up (Hide label keeps it hidden).
				if (GAtlas.Overlay.IsValid()) { ShowOverlay(*Current, GAtlas.Stops[Index]); }
			}
			return false;
		}), 0.5f);
}

void AcDungeonAtlas::HideOverlay()
{
	const TSharedPtr<SWidget> Overlay = GAtlas.Overlay.Pin();
	if (UGameViewportClient* Viewport = GAtlas.OverlayViewport.Get(); Viewport && Overlay)
	{
		Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
	}
	GAtlas.Overlay.Reset();
	GAtlas.Text.Reset();
	GAtlas.OverlayViewport.Reset();
}

bool AcDungeonAtlas::Visit(UWorld* World, int32 Index, FString& OutCommand, FString& OutError)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (!Bridge)
	{
		OutError = TEXT("The atlas needs Play in Editor in world.");
		return false;
	}
	if (GAtlas.Stops.IsEmpty())
	{
		OutError = TEXT("The atlas has no stops.");
		return false;
	}
	const int32 Count = GAtlas.Stops.Num();
	const int32 Target = (Index % Count + Count) % Count;
	const FStop& Stop = GAtlas.Stops[Target];
	// Where the character starts, read before the teleport is published: the client may arrive before the watch starts.
	uint32 Start = 0;
	const bool bHaveStart = ReadPlayerCell(World, Start);
	OutCommand = FString::Printf(TEXT("@teleloc %s %.4f %.4f %.4f %.6f %.6f %.6f %.6f"), *Stop.StandCell,
		Stop.Position.X, Stop.Position.Y, Stop.Position.Z, Stop.Rotation.W, Stop.Rotation.X, Stop.Rotation.Y, Stop.Rotation.Z);
	if (!Bridge->RequestChatCommand(OutCommand))
	{
		// The current stop stays put, so the next step retries this one.
		OutError = TEXT("The bridge refused the teleport; is the client in world?");
		return false;
	}
	// Asked after the command is queued: the teleport's hold cannot begin before the next tick.
	UAcTeleportGate* Gate = Bridge->GetDomain<UAcTeleportGate>();
	if (Gate && CVarAtlasFastTravel.GetValueOnGameThread())
	{
		Gate->RequestFastHold(static_cast<uint32>(FCString::Strtoui64(*Stop.StandCell, nullptr, 16)),
			bHaveStart ? Start : 0u);
	}
	GAtlas.Current = Target;
	HighlightStop(*World, static_cast<uint32>(FCString::Strtoui64(*Stop.Cell, nullptr, 16)));
	GAtlas.ArrivalNote.Reset();
	ShowOverlay(*World, Stop);
	WatchArrival(*World, Target, bHaveStart, Start);
	return true;
}

/** A cell's drawn finishes as the audit writes them: "slot:SURFACE" for each patch slot (every slot when none). */
static FString DrawnFinishes(const FAcEnvCell& Cell)
{
	TArray<int32> Slots;
	for (const FAcEnvCellPatch& Patch : Cell.Patches) { Slots.AddUnique(Patch.Slot); }
	if (Slots.IsEmpty())
	{
		for (int32 Slot = 0; Slot < Cell.Surfaces.Num(); ++Slot) { Slots.Add(Slot); }
	}
	Slots.Sort();
	TArray<FString> Parts;
	for (const int32 Slot : Slots)
	{
		if (Cell.Surfaces.IsValidIndex(Slot)) { Parts.Add(FString::Printf(TEXT("%d:%08X"), Slot, Cell.Surfaces[Slot])); }
	}
	return FString::Join(Parts, TEXT(" "));
}

int32 AcDungeonAtlas::FindStopForPlayer(UWorld* World, FString& OutDescription)
{
	uint32 FullCellId = 0;
	if (!ReadPlayerCell(World, FullCellId))
	{
		OutDescription = TEXT("The player's cell is not known: is Play in Editor in world?");
		return INDEX_NONE;
	}
	const UAcWorldStreamer* Streamer = World->GetSubsystem<UAcBridgeSubsystem>()->GetDomain<UAcWorldStreamer>();
	const FAcEnvCell* Cell = Streamer ? Streamer->FindEnvCellData(FullCellId) : nullptr;
	if (!Cell)
	{
		OutDescription = FString::Printf(TEXT("You are outdoors (0x%08X), not in a dungeon cell."), FullCellId);
		return INDEX_NONE;
	}
	const FString CellText = FString::Printf(TEXT("0x%08X"), FullCellId);
	const FString Shape = FString::Printf(TEXT("%08X"), Cell->ShapeKey);
	const FString Drawn = DrawnFinishes(*Cell);
	int32 Best = INDEX_NONE;
	for (int32 Index = 0; Index < GAtlas.Stops.Num(); ++Index)
	{
		const FStop& Stop = GAtlas.Stops[Index];
		if (Stop.Shape != Shape || Stop.Drawn != Drawn)
		{
			continue;
		}
		if (Stop.Cell == CellText)
		{
			Best = Index;
			break;
		}
		if (Best == INDEX_NONE || Stop.ContextCells > GAtlas.Stops[Best].ContextCells)
		{
			Best = Index;
		}
	}
	if (Best == INDEX_NONE)
	{
		OutDescription = FString::Printf(TEXT("Your cell %s (shape %s, drawn %s) is not among these stops: its family is ")
			TEXT("outside the filters or the set."), *CellText, *Shape, *Drawn);
	}
	else
	{
		OutDescription = FString::Printf(TEXT("Your cell %s is %sstop %d (shape %s)."), *CellText,
			GAtlas.Stops[Best].Cell == CellText ? TEXT("") : TEXT("in the family of "), Best + 1, *Shape);
	}
	return Best;
}

static void VisitFromConsole(UWorld* World, int32 Index, FOutputDevice& Output)
{
	FString Command;
	FString Error;
	if (!AcDungeonAtlas::Visit(World, Index, Command, Error))
	{
		Output.Logf(TEXT("%s %s"), *Error, *Command);
		return;
	}
	Output.Logf(TEXT("AC_DUNGEON_ATLAS stop %d of %d: %s"), AcDungeonAtlas::GetCurrent() + 1,
		AcDungeonAtlas::GetStopCount(), *Command);
}

static void RunDungeonAtlas(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	const FString Verb = Arguments.IsEmpty() ? FString(TEXT("list")) : Arguments[0].ToLower();
	FString Error;
	if (Verb == TEXT("load"))
	{
		if (AcDungeonAtlas::Load(Error)) { Output.Logf(TEXT("AC_DUNGEON_ATLAS loaded %d stops"), GAtlas.Stops.Num()); }
		else { Output.Log(Error); }
		return;
	}
	if (Verb == TEXT("hide"))
	{
		AcDungeonAtlas::HideOverlay();
		return;
	}
	// A new atlas was written: read it before stepping.
	if (!AcDungeonAtlas::LoadIfChanged(Error))
	{
		Output.Log(Error);
		return;
	}
	const int32 Current = GAtlas.Current;
	if (Verb == TEXT("next"))
	{
		VisitFromConsole(World, Current + 1, Output);
	}
	else if (Verb == TEXT("prev"))
	{
		VisitFromConsole(World, Current == INDEX_NONE ? -1 : Current - 1, Output);
	}
	else if (Verb == TEXT("go") && Arguments.Num() == 2 && Arguments[1].IsNumeric())
	{
		VisitFromConsole(World, FCString::Atoi(*Arguments[1]) - 1, Output);
	}
	else if (Verb == TEXT("here"))
	{
		VisitFromConsole(World, FMath::Max(Current, 0), Output);
	}
	else if (Verb == TEXT("where"))
	{
		FString Description;
		AcDungeonAtlas::FindStopForPlayer(World, Description);
		Output.Log(Description);
	}
	else if (Verb == TEXT("list"))
	{
		for (int32 Index = 0; Index < GAtlas.Stops.Num(); ++Index)
		{
			Output.Logf(TEXT("%s%d %s | %s"), Index == Current ? TEXT("> ") : TEXT("  "), Index + 1,
				*GAtlas.Stops[Index].Cell, *FString::Join(GAtlas.Stops[Index].Lines, TEXT(" | ")));
		}
	}
	else
	{
		Output.Log(TEXT("ac.DungeonAtlas next | prev | go <n> | here | where | list | hide | load"));
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonAtlas(
	TEXT("ac.DungeonAtlas"),
	TEXT("Walk a dungeon coverage report's families in play: next | prev | go <n> | here | where | list | hide | load ")
	TEXT("(Tools > AcBridge > Dungeon Atlas, or tools.world_art.dungeon_atlas, writes the stops)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunDungeonAtlas));
#endif

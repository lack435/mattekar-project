#include "AcRetailMapDomain.h"

#include "AcBridgeReader.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatRegionCalendar.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcFrameContext.h"
#include "AcHousingModel.h"
#include "AcLegacyViewDomain.h"
#include "AcMapRetailLayout.h"
#include "AcMessageShadowDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcOriginalViewUiLayout.h"
#include "AcRetailHouseReport.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "ac_bridge_protocol.h"
#include <filesystem>

FIntPoint AcMapRetail::PlaceMarker(double EastWest, double NorthSouth, const FIntPoint& MarkerSize)
{
	// The marker box's extent, inclusive; east runs right from x0 and north runs up from y1 (the Y term is 2047 less
	// the land coordinate, so north is up). Both quotients truncate toward zero, as the client's conversion does.
	const int32 Width = MarkerX1 - MarkerX0 + 1;
	const int32 Height = MarkerY1 - MarkerY0 + 1;
	const int32 Left = MarkerX0 - MarkerSize.X / 2 + static_cast<int32>(Width * (10.0 * EastWest + 1024.0) / 2048.0);
	const int32 Top = MarkerY0 - MarkerSize.Y / 2 +
		static_cast<int32>(Height * (2047.0 - (10.0 * NorthSouth + 1024.0)) / 2048.0);
	return FIntPoint(Left, Top);
}

FString AcMapRetail::FormatCoordinates(double EastWest, double NorthSouth)
{
	const auto Letter = [](double Value, const TCHAR* Positive, const TCHAR* Negative)
	{
		return Value > 0.0 ? Positive : Value < 0.0 ? Negative : TEXT("");
	};
	return FString::Printf(TEXT("%.1f%s, %.1f%s"), FMath::Abs(NorthSouth), Letter(NorthSouth, TEXT("N"), TEXT("S")),
		FMath::Abs(EastWest), Letter(EastWest, TEXT("E"), TEXT("W")));
}

FString AcMapRetail::FormatDateTimeLabel(const AcCore::FRegionCalendar* Calendar, const TOptional<double>& GameTime)
{
	// Without the client's GameTime both strings are a space.
	FString Date(TEXT(" "));
	FString Time(TEXT(" "));
	if (Calendar && GameTime.IsSet())
	{
		if (const std::optional<AcCore::FCalendarDateTimeText> Text = AcCore::FormatCalendarDateTime(*Calendar, *GameTime))
		{
			// The calendar's names are the DAT's 8-bit strings.
			Date = FString(Text->Date.c_str());
			Time = FString(Text->Time.c_str());
		}
	}
	return FString::Printf(TEXT("Date: %s\nTime: %s"), *Date, *Time);
}

bool AcMapRetail::IsCurrentMapSnapshot(const FAcMapPlayerState& State, uint32 BridgeEpoch, uint32 PlayerIid,
	uint64 Frame)
{
	return State.bSnapshotValid && State.BridgeEpoch == BridgeEpoch && State.PlayerIid == PlayerIid &&
		State.ObservedFrame == Frame;
}

TConstArrayView<AcMapRetail::FMapNote> AcMapRetail::GetMapNotes()
{
	// X, Y, width and height in the Map element's pixels, then the town's name, in the client's table order.
	static const FMapNote Notes[] = {
		{178, 20, 11, 12, TEXT("Aerlinthe Island")},
		{18, 74, 5, 5, TEXT("Ahurenga")},
		{141, 166, 7, 6, TEXT("Al-Arqas")},
		{129, 121, 7, 6, TEXT("Al-Jalima")},
		{190, 88, 9, 8, TEXT("Arwic")},
		{19, 201, 7, 6, TEXT("Ayan Baqur")},
		{200, 190, 7, 6, TEXT("Baishi")},
		{184, 53, 5, 5, TEXT("Bandit Castle")},
		{34, 84, 5, 5, TEXT("Bluespire")},
		{44, 235, 5, 5, TEXT("Candeth Keep")},
		{180, 97, 9, 8, TEXT("Cragstone")},
		{91, 102, 5, 5, TEXT("Danby's Outpost")},
		{211, 138, 9, 8, TEXT("Dryreach")},
		{199, 106, 9, 8, TEXT("Eastham")},
		{56, 13, 5, 5, TEXT("Fiun Outpost")},
		{37, 127, 9, 8, TEXT("Fort Tethana")},
		{156, 94, 9, 8, TEXT("Glenden Wood")},
		{43, 79, 5, 5, TEXT("Greenspire")},
		{224, 177, 7, 6, TEXT("Hebian-to")},
		{164, 77, 9, 8, TEXT("Holtburg")},
		{182, 230, 7, 6, TEXT("Kara")},
		{155, 185, 7, 6, TEXT("Khayyaban")},
		{224, 218, 7, 6, TEXT("Kryst")},
		{212, 195, 7, 6, TEXT("Lin")},
		{159, 224, 5, 5, TEXT("Linvak Tukal")},
		{185, 126, 9, 8, TEXT("Lytelthorpe")},
		{235, 220, 7, 6, TEXT("MacNiall's Freehold")},
		{223, 203, 7, 6, TEXT("Mayoi")},
		{141, 53, 5, 5, TEXT("Mt Esper-Crater Village")},
		{224, 191, 7, 6, TEXT("Nanto")},
		{142, 46, 5, 5, TEXT("Neydisa")},
		{240, 128, 5, 5, TEXT("Oolutanga's Refuge")},
		{74, 79, 5, 5, TEXT("Plateau Village")},
		{148, 218, 7, 6, TEXT("Qalaba'r")},
		{26, 83, 5, 5, TEXT("Redspire")},
		{193, 114, 9, 8, TEXT("Rithwic")},
		{146, 133, 7, 6, TEXT("Samsur")},
		{50, 42, 5, 5, TEXT("Sanamar")},
		{195, 163, 7, 6, TEXT("Sawato")},
		{213, 171, 7, 6, TEXT("Shoushi")},
		{41, 25, 5, 5, TEXT("Silyun")},
		{6, 239, 15, 16, TEXT("Singularity Caul Island")},
		{100, 48, 5, 5, TEXT("Stonehold")},
		{32, 76, 5, 5, TEXT("Timaru")},
		{239, 163, 7, 6, TEXT("Tou-Tou")},
		{131, 148, 7, 6, TEXT("Tufa")},
		{112, 244, 5, 5, TEXT("Ulgrim's Island")},
		{159, 160, 7, 6, TEXT("Uziz")},
		{63, 203, 7, 6, TEXT("Wai Jhou")},
		{144, 181, 7, 6, TEXT("Xarabydun")},
		{175, 145, 7, 6, TEXT("Yanshi")},
		{121, 156, 7, 6, TEXT("Yaraq")},
		{123, 112, 7, 6, TEXT("Zaikhal")},
	};
	return Notes;
}

bool AcMapRetail::FindPositionCoordinates(uint32 CellId, double OriginX, double OriginY, double& OutEastWest,
	double& OutNorthSouth)
{
	// The outside cell is the land cell under the origin, which may lie past the landblock's own edge.
	constexpr double CellMeters = 24.0;
	constexpr int32 LandCoordinates = 255 * 8;
	if (CellId == 0u || !FMath::IsFinite(OriginX) || !FMath::IsFinite(OriginY))
	{
		return false;
	}
	const int32 X = static_cast<int32>((CellId >> 24) * 8u) + FMath::FloorToInt32(OriginX / CellMeters);
	const int32 Y = static_cast<int32>(((CellId >> 16) & 0xFFu) * 8u) + FMath::FloorToInt32(OriginY / CellMeters);
	if (X < 0 || Y < 0 || X >= LandCoordinates || Y >= LandCoordinates)
	{
		return false;
	}
	OutEastWest = AcCore::LandCoordinateToMap(X);
	OutNorthSouth = AcCore::LandCoordinateToMap(Y);
	return true;
}

void UAcRetailMapDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailMapDomain::Deinitialize()
{
	Release();
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailMapDomain::OnBridgeLost()
{
	Release();
	bOpen = false;
	bHouseTab = false;
}

void UAcRetailMapDomain::SetOpen(bool bInOpen)
{
	if (bInOpen && !bOpen)
	{
		// gmMapUI updates as it shows.
		NextRefreshSeconds = 0.0;
	}
	bOpen = bInOpen;
}

void UAcRetailMapDomain::Release()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Surface)
	{
		if (Host)
		{
			// View and session changes release directly so they do not reopen a covered page.
			Host->ReleaseWindow(*Surface);
		}
		Surface->Bind(nullptr);
	}
	Window.Reset();
	WindowAppearance.Reset();
	NextRefreshSeconds = 0.0;
}

static TOptional<int32> ReadLastLandscapePurchase(const UAcBridgeSubsystem& Subsystem, uint32 PlayerId)
{
	constexpr uint32 LastLandscapePurchase = 199;
	const UAcMessageShadowDomain* Domain = Subsystem.GetDomain<UAcMessageShadowDomain>();
	const AcCore::FPlayerDescriptionQualities* Qualities = Domain ? Domain->FindPlayerQualities(PlayerId) : nullptr;
	if (!Qualities)
	{
		return {};
	}
	const auto& Integers = Qualities->Properties.Integers.Entries;
	const auto Found = Integers.find(LastLandscapePurchase);
	return Found == Integers.end() ? 0 : Found->second;
}

void UAcRetailMapDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		// The page keeps its open state for the next time Original View shows retail's UI.
		if (Window || (Surface && Host && Host->IsHosted(*Surface)))
		{
			Release();
		}
		return;
	}
	if (!bOpen)
	{
		if (Surface)
		{
			Host->ReleasePanelPage(*Surface);
		}
		NextRefreshSeconds = 0.0;
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindowTab(AcMapRetail::WorldLayoutId, AcMapRetail::WorldRootKey,
			{});
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
		InitializeWorldPage();
	}
	UWorld* World = Subsystem->GetWorld();
	UAcRetailWindowSurface* PageSurface = World ? EnsureSurface(*World) : nullptr;
	if (!PageSurface)
	{
		return;
	}
	PageSurface->Bind(Window);
	// gmMapUI::Update on showing and then every five seconds; until the client reports where the player stands it tries
	// again each frame.
	const double Now = FPlatformTime::Seconds();
	if (Now >= NextRefreshSeconds)
	{
		if (bHouseTab)
		{
			const UAcHousingModel* Housing = Subsystem->GetHousingModel();
			const TOptional<int32> LastPurchase = ReadLastLandscapePurchase(*Subsystem, Ctx.PlayerGuid);
			Window->SetLayoutList(AcMapRetail::HouseTextList, AcMapRetail::HouseLayoutId,
				AcRetailHouse::BuildReport(Housing, LastPurchase, FDateTime::UtcNow().ToUnixTimestamp()), INDEX_NONE);
			if (Housing && Housing->IsValid())
			{
				NextRefreshSeconds = Now + AcMapRetail::RefreshSeconds;
			}
		}
		else if (const TOptional<FAcRetailMapPlayer> Player = ReadPlayer(Ctx))
		{
			Refresh(*Player, Subsystem->GetHousingModel(), ReadGameTime(Ctx));
			NextRefreshSeconds = Now + AcMapRetail::RefreshSeconds;
		}
	}
	PageSurface->Present();
	// The panels window shows this page; another page opened over it closes it, as gmPanelUI's one page at a time.
	const TWeakObjectPtr<UAcRetailMapDomain> Weak(this);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [Weak]()
	{
		if (UAcRetailMapDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(false);
		}
	};
	Actions.Reopen = [Weak]()
	{
		if (UAcRetailMapDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(true);
		}
	};
	Host->HostPanelPage(*PageSurface, Window, MoveTemp(Actions));
}

UAcRetailWindowSurface* UAcRetailMapDomain::EnsureSurface(UWorld& World)
{
	if (Surface)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(&World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcRetailMapDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailMapDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	// Stock keeps a press on the World page (re/wire/ui-input.md, The entered element).
	Surface->OnPressed = [](const FIntPoint&) { return true; };
	return Surface;
}

void UAcRetailMapDomain::InitializeWorldPage()
{
	Window->RegisterTabButton(AcMapRetail::MapTab);
	Window->RegisterTabButton(AcMapRetail::HouseTab);
	namespace Retail = AcMapRetail;
	Window->SetVisible(Retail::WorldRootKey, true);
	SelectTab(bHouseTab);
	Window->SetVisible(Retail::PlayerIcon, false);
	Window->SetVisible(Retail::HouseIcon, false);
	// PostInit's AddMapNote for each town: the note template under the Map, moved and sized over the town's glyph, its
	// name the tooltip. They show only their outline while hovered and their name; a click does nothing (retail's
	// teleport is a PSR's alone).
	const TConstArrayView<Retail::FMapNote> Notes = Retail::GetMapNotes();
	for (int32 Index = 0; Index < Notes.Num(); ++Index)
	{
		const Retail::FMapNote& Note = Notes[Index];
		const uint32 NoteId = Retail::FirstMapNote + static_cast<uint32>(Index);
		Window->AddTemplateChild(Retail::Map, Retail::MapLayoutId, Retail::MapNoteTemplate, NoteId,
			FIntRect(Note.X, Note.Y, Note.X + Note.Width, Note.Y + Note.Height));
		Window->SetElementTooltip(NoteId, Note.Name);
	}
}

void UAcRetailMapDomain::SelectTab(bool bHouse)
{
	namespace Retail = AcMapRetail;
	bHouseTab = bHouse;
	Window->SetVisible(Retail::MapPage, !bHouse);
	Window->SetVisible(Retail::HousePage, bHouse);
	Window->SetState(Retail::MapTab, bHouse ? Retail::TabClosedState : Retail::TabOpenState);
	Window->SetState(Retail::HouseTab, bHouse ? Retail::TabOpenState : Retail::TabClosedState);
	NextRefreshSeconds = 0.0;
}

TOptional<FAcRetailMapPlayer> UAcRetailMapDomain::ReadPlayer(const FAcFrameContextV2& Ctx)
{
	if (!Ctx.bInWorld || Ctx.PlayerGuid == 0u || !Ctx.Reader)
	{
		return {};
	}
	FAcRetailMapPlayer Player;
	if (!Ctx.Reader->IsNative())
	{
		// The client's own IsOutside and InqPlayerCoords (the map player snapshot). Outside with a failed query the
		// coordinates stay 0, as retail shows them.
		// The bridge publishes the frame before its map snapshot, so a snapshot from an earlier frame is no reading yet:
		// the per-frame retry goes on until the two match.
		FAcMapPlayerState State;
		if (!Ctx.Frame || !Ctx.Reader->ReadMapPlayer(State) ||
			!AcMapRetail::IsCurrentMapSnapshot(State, Ctx.BridgeEpoch, Ctx.PlayerGuid, Ctx.Frame->header.frame_index))
		{
			return {};
		}
		Player.bOutside = State.bMarkerValid;
		if (Player.bOutside && State.bCoordinateQueryValid)
		{
			Player.EastWest = State.CoordinateEastWest;
			Player.NorthSouth = State.CoordinateNorthSouth;
		}
		return Player;
	}
	// The native session: the player's cell, outside when it is a land cell.
	const TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> WorldContext =
		Ctx.PresentationProvider.GetWorldPresentationContext();
	if (!WorldContext || !WorldContext->bHavePlayerLandblock || WorldContext->PlayerCellId == 0u)
	{
		return {};
	}
	Player.bOutside = AcMapRetail::FindLandCellCoordinates(WorldContext->PlayerCellId, Player.EastWest,
		Player.NorthSouth);
	return Player;
}

TOptional<double> UAcRetailMapDomain::ReadGameTime(const FAcFrameContextV2& Ctx)
{
	// The bridge publishes the client's Timer::cur_time, the clock its GameTime runs on (synchronized to the server's);
	// the native session publishes its own synchronized clock.
	const AcLighting* Lighting = Ctx.Frame ? &Ctx.Frame->header.lighting : nullptr;
	if (!Lighting || (Lighting->flags & AC_LIGHTING_STATE_VALID) == 0u || !FMath::IsFinite(Lighting->game_time))
	{
		return {};
	}
	return Lighting->game_time;
}

const AcCore::FRegionCalendar* UAcRetailMapDomain::FindCalendar()
{
	if (!bCalendarReadAttempted)
	{
		bCalendarReadAttempted = true;
		const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		AcCore::FDatContainer Portal;
		const TSharedRef<AcCore::FRegionCalendar> Read = MakeShared<AcCore::FRegionCalendar>();
		if (!Directory.IsEmpty() && Portal.Open(std::filesystem::path(*Directory) / "client_portal.dat") &&
			AcCore::ReadDatRegionCalendar(Portal, *Read))
		{
			Calendar = Read;
		}
		else
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Retail map: no region calendar in the portal DAT in '%s'; no date or time."),
				*Directory);
		}
	}
	return Calendar.Get();
}

void UAcRetailMapDomain::Refresh(const FAcRetailMapPlayer& Player, const UAcHousingModel* Housing,
	const TOptional<double>& GameTime)
{
	namespace Retail = AcMapRetail;
	Window->SetText(Retail::DateTimeLabel, Retail::FormatDateTimeLabel(FindCalendar(), GameTime));
	// Any EnvCell (a dungeon or an interior): the coordinates are blank and the player's marker hides.
	if (Player.bOutside)
	{
		Window->SetText(Retail::CoordinateLabel, Retail::FormatCoordinates(Player.EastWest, Player.NorthSouth));
		Window->MoveElementTo(Retail::PlayerIcon,
			Retail::PlaceMarker(Player.EastWest, Player.NorthSouth, Retail::PlayerIconSize));
		Window->SetVisible(Retail::PlayerIcon, true);
	}
	else
	{
		Window->SetText(Retail::CoordinateLabel, FString());
		Window->SetVisible(Retail::PlayerIcon, false);
	}
	// The house the player owns, at its outside cell; none known, or a house retail does not mark, hides it.
	double HouseEastWest = 0.0;
	double HouseNorthSouth = 0.0;
	const bool bHouse = Housing && Housing->IsValid() && Housing->HasHouse() &&
		Housing->GetHouseType() != Retail::UnmarkedHouseType && Housing->GetCellId() > 0 &&
		Housing->GetCellId() <= MAX_uint32 &&
		Retail::FindPositionCoordinates(static_cast<uint32>(Housing->GetCellId()), Housing->GetOriginMeters().X,
			Housing->GetOriginMeters().Y, HouseEastWest, HouseNorthSouth);
	if (bHouse)
	{
		Window->MoveElementTo(Retail::HouseIcon, Retail::PlaceMarker(HouseEastWest, HouseNorthSouth, Retail::HouseIconSize));
	}
	Window->SetVisible(Retail::HouseIcon, bHouse);
}

void UAcRetailMapDomain::HandleButton(uint32 ElementId)
{
	// The close button's click is the World page's toggle.
	if (ElementId == AcMapRetail::CloseButton)
	{
		SetOpen(false);
	}
	else if (Window && ElementId == (bHouseTab ? AcMapRetail::MapTab : AcMapRetail::HouseTab))
	{
		SelectTab(!bHouseTab);
	}
}

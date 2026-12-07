#pragma once

#include "AcDomain.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "AcRetailMapDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcHousingModel;
class UAcRetailWindowSurface;
class UWorld;

namespace AcCore
{
	struct FRegionCalendar;
}

/** Where the map's player marker stands: outside with map coordinates, or inside an EnvCell (no marker, no text). */
struct FAcRetailMapPlayer
{
	bool bOutside = false;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
};

/**
 * Retail's World page on Original View's panels host (re/wire/ui-map.md). Map shows the region calendar,
 * coordinates and markers. House shows the local player's owned-property report. Registered after the map domain
 * and the housing model it reads (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailMapDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether retail's World page is open (in Original View; the Mattekar map keeps its own state). */
	bool IsOpen() const { return bOpen; }
	void SetOpen(bool bInOpen);

private:
	friend class FAcRetailMapDomainTest;
	friend class FAcRetailMapWorldPageTest;

	void Release();
	UAcRetailWindowSurface* EnsureSurface(UWorld& World);
	/**
	 * Build the town hot spots once and keep the current tab across window rebuilds. Both markers start hidden.
	 */
	void InitializeWorldPage();
	void SelectTab(bool bHouse);
	/** Where the player stands as the client reports it this frame; unset when it is not known. */
	static TOptional<FAcRetailMapPlayer> ReadPlayer(const FAcFrameContextV2& Ctx);
	/** The frame's synchronized game time (the client's on either backend); unset before it is known. */
	static TOptional<double> ReadGameTime(const FAcFrameContextV2& Ctx);
	/** The region calendar from the player's portal DAT, read the first time the page refreshes; null without one. */
	const AcCore::FRegionCalendar* FindCalendar();
	/**
	 * gmMapUI::Update: the date and time label at GameTime, the coordinates line and the player's and the house's
	 * markers.
	 */
	void Refresh(const FAcRetailMapPlayer& Player, const UAcHousingModel* Housing, const TOptional<double>& GameTime);
	void HandleButton(uint32 ElementId);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/** The region calendar the date and time come from, once read; null when the portal DAT has none. */
	TSharedPtr<const AcCore::FRegionCalendar> Calendar;
	bool bCalendarReadAttempted = false;
	/** When the page refreshes next (FPlatformTime seconds); zero refreshes on the next tick it shows. */
	double NextRefreshSeconds = 0.0;
	bool bOpen = false;
	bool bHouseTab = false;
};

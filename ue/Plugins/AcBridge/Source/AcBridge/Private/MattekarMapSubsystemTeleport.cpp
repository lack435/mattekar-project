#include "MattekarMapSubsystem.h"

#include "AcMapCoordinates.h"

// Dev helper (#4917): Ctrl+click on the Map teleports an admin character there, through the server's own @tele.

void UMattekarMapSubsystem::SetTeleportAllowed(bool bAllowed)
{
	bTeleportAllowed = bAllowed;
	if (!bAllowed)
	{
		bTeleportPending = false;
	}
}

bool UMattekarMapSubsystem::RequestTeleport(FVector2D Normalized)
{
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (!bTeleportAllowed || !AcMapCoordinates::FromNormalized(Normalized, EastWest, NorthSouth))
	{
		return false;
	}
	bTeleportPending = true;
	TeleportEastWest = EastWest;
	TeleportNorthSouth = NorthSouth;
	SetMarkerPlayerMessage(FText::Format(NSLOCTEXT("MattekarMap", "Teleporting", "Teleporting to {0}."),
		FText::FromString(FString::Printf(TEXT("%.1f%c, %.1f%c"), FMath::Abs(NorthSouth), NorthSouth >= 0.0 ? 'N' : 'S',
			FMath::Abs(EastWest), EastWest >= 0.0 ? 'E' : 'W'))).ToString(), false);
	return true;
}

bool UMattekarMapSubsystem::ConsumeTeleportRequest(double& OutEastWest, double& OutNorthSouth)
{
	if (!bTeleportPending)
	{
		return false;
	}
	bTeleportPending = false;
	OutEastWest = TeleportEastWest;
	OutNorthSouth = TeleportNorthSouth;
	return true;
}

void UMattekarMapSubsystem::ReportTeleportNotSent()
{
	SetMarkerPlayerMessage(NSLOCTEXT("MattekarMap", "TeleportNotSent", "The teleport could not be sent. Try again.")
		.ToString(), true);
}

FString UMattekarMapSubsystem::MakeTeleportCommand(double EastWest, double NorthSouth)
{
	// ACE's @tele takes latitude then longitude, as retail's coordinates read ("@tele 42.1N 33.6E"); two places of
	// decimals put the character within a few metres of the click.
	return FString::Printf(TEXT("@tele %.2f%c %.2f%c"), FMath::Abs(NorthSouth), NorthSouth >= 0.0 ? 'N' : 'S',
		FMath::Abs(EastWest), EastWest >= 0.0 ? 'E' : 'W');
}

#include "AcRetailHouseReport.h"

#include "AcHousingModel.h"
#include "AcMapRetailLayout.h"
#include "Internationalization/Text.h"

#include <ctime>

static FString FormatHouseTime(int64 UnixTime)
{
	if (UnixTime <= 0)
	{
		return TEXT("N/A");
	}
	const std::time_t Time = static_cast<std::time_t>(UnixTime);
	std::tm Local{};
#if PLATFORM_WINDOWS
	if (localtime_s(&Local, &Time) != 0)
#else
	if (!localtime_r(&Time, &Local))
#endif
	{
		return TEXT("N/A");
	}
	const int32 Hour = Local.tm_hour % 12;
	return FString::Printf(TEXT("%d/%d/%d %d:%02d:%02d %s"), Local.tm_mon + 1, Local.tm_mday,
		Local.tm_year + 1900, Hour ? Hour : 12, Local.tm_min, Local.tm_sec, Local.tm_hour < 12 ? TEXT("AM") : TEXT("PM"));
}

static void AddHouseRow(TArray<FAcRetailListRow>& Rows, FString Text, TOptional<uint32> Color = {})
{
	FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
	Row.TemplateKey = AcMapRetail::HouseTextEntry;
	Row.bFitText = true;
	FAcRetailListField& Field = Row.Fields.AddDefaulted_GetRef();
	Field.ElementId = Row.TemplateKey;
	Field.Text = MoveTemp(Text);
	Field.TextColor = Color;
}

static void AddHouseDate(TArray<FAcRetailListRow>& Rows, const TCHAR* Label, int64 UnixTime)
{
	AddHouseRow(Rows, FString::Printf(TEXT("%s: %s"), Label, *FormatHouseTime(UnixTime)));
}

static void AddPaymentList(TArray<FAcRetailListRow>& Rows, const TCHAR* Label,
	TConstArrayView<FAcHousingPaymentValue> Payments, bool bIncludePaid)
{
	TArray<FString> Entries;
	for (const FAcHousingPaymentValue& Payment : Payments)
	{
		const FString Required = FText::AsNumber(Payment.Required).ToString();
		const FString Paid = bIncludePaid ? FText::AsNumber(Payment.Paid).ToString() + TEXT("/") : FString();
		Entries.Add(Paid + Required + TEXT(" ") + Payment.DisplayName());
	}
	AddHouseRow(Rows, FString(Label) + TEXT("\n") + FString::Join(Entries, TEXT(", ")));
}

TArray<FAcRetailListRow> AcRetailHouse::BuildReport(const UAcHousingModel* Housing,
	TOptional<int32> LastLandscapePurchase, int64 Now)
{
	TArray<FAcRetailListRow> Rows;
	if (!Housing || !Housing->IsValid())
	{
		return Rows;
	}

	constexpr int64 SecondsPerDay = 24 * 60 * 60;
	constexpr int64 LandscapePeriod = 30 * SecondsPerDay;
	constexpr int64 ApartmentPeriod = 90 * SecondsPerDay;
	constexpr uint32 RentDueColor = 0xFFFF8080u;
	constexpr uint32 RentCoveredColor = 0xFF00FF00u;
	const bool bOwned = Housing->HasHouse();
	if (bOwned)
	{
		const TArray<FAcHousingPaymentValue> Purchase = Housing->GetPurchaseRequirements();
		const TArray<FAcHousingPaymentValue> Maintenance = Housing->GetMaintenanceRequirements();
		AddPaymentList(Rows, TEXT("The purchase price for this dwelling is:"), Purchase, false);
		AddPaymentList(Rows, TEXT("Rent:"), Maintenance, true);
		bool bFullyPaid = true;
		for (const FAcHousingPaymentValue& Payment : Maintenance)
		{
			bFullyPaid &= Payment.Remaining() == 0;
		}
		const bool bMaintenanceSatisfied = Housing->GetMaintenanceStateValue() != 0 || bFullyPaid;
		const bool bApartment = Housing->GetHouseType() == AcMapRetail::UnmarkedHouseType;
		const int64 Period = bApartment ? ApartmentPeriod : LandscapePeriod;
		AddHouseDate(Rows, TEXT("Bought"), Housing->GetPurchaseTime());
		if (Housing->GetMaintenanceTime() > 0)
		{
			const int64 CurrentEnd = Housing->GetMaintenanceTime() + Period;
			AddHouseDate(Rows, TEXT("This maintenance period ends"), CurrentEnd);
			AddHouseDate(Rows, TEXT("Maintenance is next due"), CurrentEnd + (bMaintenanceSatisfied ? Period : 0));
		}

		double EastWest = 0.0;
		double NorthSouth = 0.0;
		const int64 Cell = Housing->GetCellId();
		const FVector Origin = Housing->GetOriginMeters();
		if (!bApartment && Cell > 0 && Cell <= MAX_uint32 &&
			AcMapRetail::FindPositionCoordinates(static_cast<uint32>(Cell), Origin.X, Origin.Y, EastWest, NorthSouth))
		{
			AddHouseRow(Rows, TEXT("Location: ") + AcMapRetail::FormatCoordinates(EastWest, NorthSouth));
		}
		if (bMaintenanceSatisfied)
		{
			AddHouseRow(Rows, TEXT("The maintenance has already been paid for this period. You may not prepay next period's maintenance."),
				RentCoveredColor);
		}
		else
		{
			AddHouseRow(Rows, FString::Printf(TEXT("Warning!  You have not paid your maintenance costs for the last %d day maintenance period.  Please pay these costs by this deadline or you will lose your house, and all your items within it."),
				bApartment ? 90 : 30), RentDueColor);
		}
	}
	else
	{
		AddHouseRow(Rows, TEXT("You do not currently own a house."));
	}

	if (LastLandscapePurchase.IsSet())
	{
		const int64 PurchaseAllowed = LastLandscapePurchase.GetValue() + LandscapePeriod;
		if (LastLandscapePurchase.GetValue() > 0 && Now <= PurchaseAllowed)
		{
			AddHouseRow(Rows, FString::Printf(TEXT("You may buy another landscape house at %s. This restriction does not apply to apartments."),
				*FormatHouseTime(PurchaseAllowed)));
		}
		else
		{
			AddHouseRow(Rows, bOwned ? TEXT("You may buy another house immediately after you abandon this one.") :
				TEXT("You may buy another house immediately."));
		}
	}
	return Rows;
}

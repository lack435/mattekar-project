#include "AcWeatherUserSettings.h"

#include "AcBridgeLog.h"
#include "MattekarPlayerSettings.h"

UAcWeatherUserSettings* UAcWeatherUserSettings::Get()
{
	return GetMutableDefault<UAcWeatherUserSettings>();
}

EAcWeatherQuality UAcWeatherUserSettings::GetQuality() const
{
	return UMattekarPlayerSettings::Get()->GetWeatherQuality();
}

void UAcWeatherUserSettings::SetQuality(EAcWeatherQuality Value)
{
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	Settings->SetWeatherQuality(Value);
	FString Error;
	if (!Settings->SaveValidated(Error))
	{
		UE_LOG(LogAcWeather, Warning, TEXT("Weather settings save failed: %s"), *Error);
	}
}

bool UAcWeatherUserSettings::GetReduceLightningFlashes() const
{
	return UMattekarPlayerSettings::Get()->GetReduceLightningFlashes();
}

void UAcWeatherUserSettings::SetReduceLightningFlashes(bool bValue)
{
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	Settings->SetReduceLightningFlashes(bValue);
	FString Error;
	if (!Settings->SaveValidated(Error))
	{
		UE_LOG(LogAcWeather, Warning, TEXT("Weather settings save failed: %s"), *Error);
	}
}

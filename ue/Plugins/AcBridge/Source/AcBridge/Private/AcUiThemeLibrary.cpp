#include "AcUiThemeLibrary.h"

#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "MattekarPlayerSettings.h"

#include "Algo/Find.h"

FLinearColor UAcUiThemeLibrary::GetThemeColor(FName Token, FLinearColor Fallback)
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	if (const FLinearColor* Found = AcUiTheme::Get().Find(Token, bHighContrast))
	{
		return *Found;
	}
	// A pure node runs every frame it is pulled: warn once per unknown token.
	static TSet<FName> Warned;
	bool bAlreadyWarned = false;
	Warned.Add(Token, &bAlreadyWarned);
	if (!bAlreadyWarned)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Theme: no token '%s' in schema version %d; using the fallback colour"),
			*Token.ToString(), AcUiTheme::SchemaVersion);
	}
	return Fallback;
}

namespace
{
	/** Warn once per unknown name: a pure node runs every frame it is pulled. */
	void WarnUnknownOnce(const TCHAR* What, FName Name, const TCHAR* Instead)
	{
		static TSet<FName> Warned;
		bool bAlreadyWarned = false;
		Warned.Add(FName(*FString::Printf(TEXT("%s:%s"), What, *Name.ToString())), &bAlreadyWarned);
		if (!bAlreadyWarned)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Theme: no text %s '%s'; using %s"), What, *Name.ToString(), Instead);
		}
	}
}

FSlateFontInfo UAcUiThemeLibrary::GetThemeFont(FName Role, FName Surface, int32 Size)
{
	using AcTextStyle::EAcTextRole;
	using AcTextStyle::EAcTextSurface;
	static const TPair<FName, EAcTextRole> Roles[] = {
		{TEXT("Title"), EAcTextRole::Title}, {TEXT("Brand"), EAcTextRole::Brand},
		{TEXT("Heading"), EAcTextRole::Heading}, {TEXT("Identity"), EAcTextRole::Identity},
		{TEXT("Body"), EAcTextRole::Body}, {TEXT("Lore"), EAcTextRole::Lore},
		{TEXT("Caption"), EAcTextRole::Caption}, {TEXT("Button"), EAcTextRole::Button},
		{TEXT("Badge"), EAcTextRole::Badge}, {TEXT("WindowTitle"), EAcTextRole::WindowTitle},
		{TEXT("Tab"), EAcTextRole::Tab},
	};
	static const TPair<FName, EAcTextSurface> Surfaces[] = {
		{TEXT("Shell"), EAcTextSurface::Shell}, {TEXT("Settings"), EAcTextSurface::Settings},
		{TEXT("Hud"), EAcTextSurface::Hud},
	};
	EAcTextRole ResolvedRole = EAcTextRole::Body;
	const TPair<FName, EAcTextRole>* FoundRole = Algo::FindBy(Roles, Role, &TPair<FName, EAcTextRole>::Key);
	if (FoundRole != nullptr)
	{
		ResolvedRole = FoundRole->Value;
	}
	else
	{
		WarnUnknownOnce(TEXT("role"), Role, TEXT("Body"));
	}
	EAcTextSurface ResolvedSurface = EAcTextSurface::Hud;
	const TPair<FName, EAcTextSurface>* FoundSurface =
		Algo::FindBy(Surfaces, Surface, &TPair<FName, EAcTextSurface>::Key);
	if (FoundSurface != nullptr)
	{
		ResolvedSurface = FoundSurface->Value;
	}
	else
	{
		WarnUnknownOnce(TEXT("surface"), Surface, TEXT("Hud"));
	}
	return AcTextStyle::Font(ResolvedRole, ResolvedSurface, FMath::Max(0, Size));
}

int32 UAcUiThemeLibrary::GetThemeSchemaVersion()
{
	return AcUiTheme::SchemaVersion;
}

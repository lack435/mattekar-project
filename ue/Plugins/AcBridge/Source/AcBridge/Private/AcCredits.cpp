#include "AcCredits.h"

#include "AcBridgeLog.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	const TCHAR* ManifestSchema = TEXT("mattekar.third-party.v1");

	/** "Inc." ends its own sentence; "By Epic Games, Inc.." would not. */
	FString WithoutTrailingPeriod(FString Text)
	{
		Text.TrimEndInline();
		Text.RemoveFromEnd(TEXT("."));
		return Text;
	}

	/** A statement as the licence gives it: the manifest is ASCII, so the registered sign and
	 * the en dash in Epic's notice arrive as {registered} and {dash}. */
	FString FillStatement(const FString& Statement, int32 Year)
	{
		return Statement
			.Replace(TEXT("{year}"), *FString::FromInt(Year))
			.Replace(TEXT("{registered}"), *FString::Chr(TCHAR(0x00AE)))
			.Replace(TEXT("{dash}"), *FString::Chr(TCHAR(0x2013)));
	}
}

FString AcCredits::ManifestPath()
{
	return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/UI/Credits/components.json"));
}

bool AcCredits::Parse(const FString& Json, TFunctionRef<bool(const FString&)> IsPluginPresent,
	int32 Year, TArray<FAcCreditsSection>& OutSections, FString& OutError)
{
	OutSections.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("not JSON");
		return false;
	}
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Components = nullptr;
	if (!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != ManifestSchema ||
		!Root->TryGetArrayField(TEXT("components"), Components))
	{
		OutError = FString::Printf(TEXT("not a %s manifest"), ManifestSchema);
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Components)
	{
		const TSharedPtr<FJsonObject> Component = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Component.IsValid())
		{
			continue;
		}
		bool bOwn = false;
		Component->TryGetBoolField(TEXT("own"), bOwn);
		FString Plugin;
		if (bOwn || (Component->TryGetStringField(TEXT("game_plugin"), Plugin) && !IsPluginPresent(Plugin)))
		{
			continue;
		}
		auto Field = [&Component](const TCHAR* Name)
		{
			FString Text;
			Component->TryGetStringField(Name, Text);
			return Text;
		};
		FAcCreditsSection& Section = OutSections.AddDefaulted_GetRef();
		Section.Heading = Field(TEXT("name"));
		const FString By = Field(TEXT("by"));
		const FString Use = Field(TEXT("use"));
		if (!By.IsEmpty())
		{
			Section.Lines.Add(Use.IsEmpty()
				? FString::Printf(TEXT("By %s."), *WithoutTrailingPeriod(By))
				: FString::Printf(TEXT("By %s. %s."), *WithoutTrailingPeriod(By), *WithoutTrailingPeriod(Use)));
		}
		const FString Licence = Field(TEXT("licence"));
		if (!Licence.IsEmpty())
		{
			Section.Lines.Add(FString::Printf(TEXT("Licence: %s."), *WithoutTrailingPeriod(Licence)));
		}
		const TArray<TSharedPtr<FJsonValue>>* Statements = nullptr;
		if (Component->TryGetArrayField(TEXT("statement"), Statements))
		{
			for (const TSharedPtr<FJsonValue>& Statement : *Statements)
			{
				Section.Lines.Add(FillStatement(Statement->AsString(), Year));
			}
		}
	}
	return true;
}

bool AcCredits::IsPluginPresent(const FString& PluginName)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	return Plugin.IsValid() && Plugin->IsEnabled();
}

TArray<FAcCreditsSection> AcCredits::Load()
{
	TArray<FAcCreditsSection> Sections;
	FString Json;
	FString Error;
	if (!FFileHelper::LoadFileToString(Json, *ManifestPath()))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Credits: %s could not be read"), *ManifestPath());
	}
	else if (!Parse(Json, [](const FString& Name) { return IsPluginPresent(Name); },
		FDateTime::Now().GetYear(), Sections, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Credits: %s: %s"), *ManifestPath(), *Error);
	}
	return Sections;
}

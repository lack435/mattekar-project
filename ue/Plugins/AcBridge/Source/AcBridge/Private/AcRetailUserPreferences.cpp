#include "AcRetailUserPreferences.h"

#include "AcBridgeSubsystem.h"
#include "AcCore/AcRetailRenderPreferences.h"
#include "AcRetailOptionsDomain.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

FString AcRetailUserPreferences::GetPath()
{
#if WITH_EDITOR
	// Keep live automation's Options writes and preference readers on the same disposable file.
	FString FixturePath;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarRetailPreferences="), FixturePath) && !FixturePath.IsEmpty())
	{
		return FPaths::ConvertRelativePathToFull(FixturePath);
	}
#endif
	return FPaths::Combine(FPlatformProcess::UserDir(), TEXT("Asheron's Call"), TEXT("UserPreferences.ini"));
}

FString AcRetailUserPreferences::Read(const TCHAR* Name)
{
	return FString(UTF8_TO_TCHAR(AcCore::ReadUserPreference(*GetPath(), TCHAR_TO_UTF8(Name)).c_str()));
}

bool FAcRetailPreferenceWatch::Poll()
{
	const uint32 Revision = AcCore::GetUserPreferencesRevision();
	if (SeenRevision.IsSet() && SeenRevision.GetValue() == Revision)
	{
		return false;
	}
	SeenRevision = Revision;
	return true;
}

FAcRetailPreferenceReader::~FAcRetailPreferenceReader()
{
	Release();
}

bool FAcRetailPreferenceReader::Poll(const UAcBridgeSubsystem* Subsystem)
{
	UAcRetailOptionsDomain* Options = Source.Get();
	if (!Options && Subsystem)
	{
		Options = Subsystem->GetDomain<UAcRetailOptionsDomain>();
	}
	return PollOptions(Options);
}

bool FAcRetailPreferenceReader::PollOptions(UAcRetailOptionsDomain* Options)
{
	const UAcRetailOptionsDomain* Current = Source.Get();
	if (Options != Current || (bBound && !Current))
	{
		// A new Options domain (or none): previews from the old one no longer apply.
		Release();
		Source = Options;
		bBound = Options != nullptr;
		bChanged = true;
	}
	const bool bWritten = Watch.Poll();
	const bool bStale = bWritten || bChanged;
	bChanged = false;
	return bStale;
}

FString FAcRetailPreferenceReader::Read(const TCHAR* Name)
{
	const FString Key(Name);
	UAcRetailOptionsDomain* Options = Source.Get();
	if (Options && !Bindings.Contains(Key))
	{
		// Registering reports a pending edit at once; this Read returns it, so it is not a change to poll again for.
		const bool bWasChanged = bChanged;
		const FDelegateHandle Handle = Options->RegisterPreferencePreview(Name,
			[this, Key](const FString& Value)
			{
				Previews.Add(Key, Value);
				bChanged = true;
			},
			[this, Key]()
			{
				Previews.Remove(Key);
				bChanged = true;
			});
		bChanged = bWasChanged;
		if (Handle.IsValid())
		{
			Bindings.Add(Key, Handle);
		}
	}
	if (const FString* Preview = Previews.Find(Key))
	{
		return *Preview;
	}
	return AcRetailUserPreferences::Read(Name);
}

void FAcRetailPreferenceReader::Release()
{
	if (UAcRetailOptionsDomain* Options = Source.Get())
	{
		for (const TPair<FString, FDelegateHandle>& Binding : Bindings)
		{
			Options->UnregisterPreferencePreview(*Binding.Key, Binding.Value);
		}
	}
	Bindings.Reset();
	Previews.Reset();
	Source.Reset();
	bBound = false;
}

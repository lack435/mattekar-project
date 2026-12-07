#include "AcLocalSettingsScope.h"

#include "AcBridgeInstance.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

FString AcLocalSettingsScope::AccountsIndexPath()
{
	FString AccountsPath = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_ACCOUNTS_FILE"));
	if (AccountsPath.IsEmpty())
	{
		FString UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
		if (UserProfile.IsEmpty())
		{
			const FString HomeDrive =
				FPlatformMisc::GetEnvironmentVariable(TEXT("HOMEDRIVE"));
			const FString HomePath =
				FPlatformMisc::GetEnvironmentVariable(TEXT("HOMEPATH"));
			if (!HomeDrive.IsEmpty() && !HomePath.IsEmpty())
			{
				UserProfile = HomeDrive + HomePath;
			}
		}
		if (UserProfile.IsEmpty())
		{
			UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
		}
		if (UserProfile.IsEmpty())
		{
			return FString();
		}
		AccountsPath = FPaths::Combine(UserProfile, TEXT(".mattekar"), TEXT("accounts.json"));
	}
	return AccountsPath;
}

FString AcLocalSettingsScope::ActiveClientLeasePath()
{
	const FString AccountsPath = AccountsIndexPath();
	if (AccountsPath.IsEmpty())
	{
		return FString();
	}
	// One client slot per bridge instance (#4718), named as stack/credential_store.py names it:
	// active-client.lock for instance 0, active-client.i<n>.lock for instance n.
	const uint32 Instance = AcBridgeInstance::Get();
	const FString LeaseName = Instance == 0u
		? FString(TEXT("active-client.lock"))
		: FString::Printf(TEXT("active-client.i%u.lock"), Instance);
	return FPaths::Combine(FPaths::GetPath(AccountsPath), LeaseName);
}

static bool HostNameMatchesLocal(const FString& Host)
{
	FString FirstLabel = Host;
	int32 Dot = INDEX_NONE;
	if (FirstLabel.FindChar(TEXT('.'), Dot))
	{
		FirstLabel.LeftInline(Dot, EAllowShrinking::No);
	}
	return FirstLabel.Equals(FPlatformProcess::ComputerName(), ESearchCase::IgnoreCase);
}

static bool IsValidTokenWithPrefix(const FString& Token, const TCHAR* Prefix)
{
	bool bValid = Token.StartsWith(Prefix, ESearchCase::CaseSensitive) && Token.Len() == 19;
	for (int32 Index = 3; bValid && Index < Token.Len(); ++Index)
	{
		bValid = FChar::IsHexDigit(Token[Index]) && !FChar::IsUpper(Token[Index]);
	}
	return bValid;
}

bool AcLocalSettingsScope::IsValidV1Token(const FString& Token)
{
	return IsValidTokenWithPrefix(Token, TEXT("v1-"));
}

bool AcLocalSettingsScope::IsValidInventoryToken(const FString& Token)
{
	return IsValidTokenWithPrefix(Token, TEXT("v2-"));
}

FString AcLocalSettingsScope::DeriveInventoryCharacterScope(
	const FString& AccountToken, uint32 PlayerGuid)
{
	if (!IsValidV1Token(AccountToken) || PlayerGuid == 0u)
	{
		return FString();
	}
	uint64 Value = 14695981039346656037ull;
	for (const TCHAR Unit : AccountToken)
	{
		Value ^= static_cast<uint16>(Unit);
		Value *= 1099511628211ull;
	}
	Value ^= static_cast<uint16>(TEXT('\n'));
	Value *= 1099511628211ull;
	for (uint32 Shift = 0u; Shift < 32u; Shift += 8u)
	{
		Value ^= (PlayerGuid >> Shift) & 0xFFu;
		Value *= 1099511628211ull;
	}
	return FString::Printf(
		TEXT("v2-%016llx"), static_cast<unsigned long long>(Value));
}

FAcLocalAccountScope AcLocalSettingsScope::ResolveAccountScope()
{
	FAcLocalAccountScope Result;
	Result.Token = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	if (Result.Token.IsEmpty())
	{
		Result.Token = TEXT("LocalDefault");
		Result.Section = TEXT("Mattekar.Input.Account.LocalDefault");
		Result.Diagnostic = TEXT("Local Default (manual/editor launch)");
		Result.bLocalDefault = true;
		Result.bWritable = true;
		return Result;
	}
	if (!IsValidV1Token(Result.Token))
	{
		Result.Diagnostic = TEXT("Invalid MATTEKAR_ACCOUNT_SCOPE; safe defaults are read-only");
		Result.Token.Reset();
		return Result;
	}
	Result.Section = FString::Printf(TEXT("Mattekar.Input.Account.%s"), *Result.Token);
	Result.Diagnostic = FString::Printf(TEXT("Account %s"), *Result.Token);
	Result.bWritable = true;
	return Result;
}

void AcLocalSettingsScope::SetAccountScope(const FString& Token)
{
	const FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *Token);
	if (Previous != Token)
	{
		OnAccountScopeChanged().Broadcast();
	}
}

FSimpleMulticastDelegate& AcLocalSettingsScope::OnAccountScopeChanged()
{
	static FSimpleMulticastDelegate Changed;
	return Changed;
}

FAcLocalInventoryScope AcLocalSettingsScope::ResolveInventoryScope(
	uint32 ExpectedWriterPid, uint32 PlayerGuid)
{
	FAcLocalInventoryScope Result;
	if (PlayerGuid == 0u)
	{
		Result.Diagnostic = TEXT("authoritative player identity pending");
		return Result;
	}
	const FString EnvironmentAccountToken =
		FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	const FString LeasePath = ActiveClientLeasePath();
	FString LeaseDiagnostic;
	if (ExpectedWriterPid != 0u && !LeasePath.IsEmpty() && FPaths::FileExists(LeasePath))
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *LeasePath))
		{
			LeaseDiagnostic = TEXT("live-client lease could not be read; using environment fallback");
		}
		else
		{
			const TSharedRef<TJsonReader<>> LeaseReader = TJsonReaderFactory<>::Create(Text);
			double ClientPidNumber = 0.0;
			FString LeaseHost;
			FString LeaseComputerName;
			if (!FJsonSerializer::Deserialize(LeaseReader, Root) || !Root.IsValid() ||
				!Root->TryGetStringField(TEXT("host"), LeaseHost) || LeaseHost.IsEmpty() ||
				!Root->TryGetNumberField(TEXT("client_pid"), ClientPidNumber) ||
				ClientPidNumber < 1.0 || ClientPidNumber > static_cast<double>(MAX_uint32))
			{
				LeaseDiagnostic =
					TEXT("live-client lease is incomplete or malformed; using environment fallback");
			}
			else
			{
				Root->TryGetStringField(TEXT("computer_name"), LeaseComputerName);
				const uint32 ClientPid = static_cast<uint32>(ClientPidNumber);
				if (static_cast<double>(ClientPid) != ClientPidNumber)
				{
					LeaseDiagnostic =
						TEXT("live-client lease pid is invalid; using environment fallback");
				}
				else if (!HostNameMatchesLocal(LeaseHost) &&
					!HostNameMatchesLocal(LeaseComputerName))
				{
					LeaseDiagnostic =
						TEXT("live-client lease belongs to another host; using environment fallback");
				}
				else if (ClientPid != ExpectedWriterPid)
				{
					if (FPlatformProcess::IsApplicationRunning(ClientPid))
					{
						Result.Diagnostic =
							TEXT("live-client lease belongs to a different running client");
						return Result;
					}
					LeaseDiagnostic =
						TEXT("stale live-client lease; using environment fallback");
				}
				else
				{
					const TSharedPtr<FJsonObject>* Scopes = nullptr;
					FString AccountToken;
					if (!Root->TryGetObjectField(TEXT("presentation_scopes"), Scopes) ||
						Scopes == nullptr || !Scopes->IsValid() ||
						!(*Scopes)->TryGetStringField(
							TEXT("MATTEKAR_ACCOUNT_SCOPE"), AccountToken) ||
						!IsValidV1Token(AccountToken))
					{
						Result.Diagnostic =
							TEXT("live-client lease has no valid opaque account scope");
						return Result;
					}
					Result.Token = DeriveInventoryCharacterScope(AccountToken, PlayerGuid);
					Result.bWritable = true;
					Result.Diagnostic = TEXT("live-client lease plus authoritative player identity");
					return Result;
				}
			}
		}
	}

	if (IsValidV1Token(EnvironmentAccountToken))
	{
		Result.Token = DeriveInventoryCharacterScope(EnvironmentAccountToken, PlayerGuid);
		Result.bWritable = true;
		Result.Diagnostic = LeaseDiagnostic.IsEmpty()
			? TEXT("process environment plus authoritative player identity")
			: FString::Printf(TEXT("%s; process environment accepted"), *LeaseDiagnostic);
	}
	else if (!EnvironmentAccountToken.IsEmpty())
	{
		Result.Diagnostic = TEXT("invalid MATTEKAR_ACCOUNT_SCOPE");
	}
	else
	{
		Result.Diagnostic = LeaseDiagnostic.IsEmpty()
			? TEXT("opaque account scope unavailable") : LeaseDiagnostic;
	}
	return Result;
}

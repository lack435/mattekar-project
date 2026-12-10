#include "AcLobbyStore.h"

#include "AcBridgeLog.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Util/AcAtomicFile.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <wincred.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

/** A lobby.json bigger than this is not ours (hundreds of servers and accounts fit in a fraction). */
static constexpr int64 AcLobbyMaxStateBytes = 1024 * 1024;
static constexpr int32 AcLobbyMaxTextLength = 1024;

const FAcLobbyServer* FAcLobbyState::FindServer(const FString& Id) const
{
	return Servers.FindByPredicate([&Id](const FAcLobbyServer& Server) { return Server.Id == Id; });
}

FAcLobbyServer* FAcLobbyState::FindServer(const FString& Id)
{
	return Servers.FindByPredicate([&Id](const FAcLobbyServer& Server) { return Server.Id == Id; });
}

const FAcLobbyServer* FAcLobbyState::FindServerAt(const FString& Host, int32 Port) const
{
	return Servers.FindByPredicate([&Host, Port](const FAcLobbyServer& Server)
	{
		return Server.Port == Port && Server.Host.Equals(Host, ESearchCase::IgnoreCase);
	});
}

const FAcLobbyAccount* FAcLobbyState::FindAccount(const FString& Id) const
{
	return Accounts.FindByPredicate([&Id](const FAcLobbyAccount& Account) { return Account.Id == Id; });
}

FString AcLobbyStore::DefaultDirectory()
{
	const FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	if (!InstallRoot.IsEmpty())
	{
		return FPaths::Combine(InstallRoot, TEXT("Login"));
	}
	const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	return LocalAppData.IsEmpty() ? FString() : FPaths::Combine(LocalAppData, TEXT("Mattekar"), TEXT("Login"));
}

FString AcLobbyStore::StatePath(const FString& Directory)
{
	return Directory.IsEmpty() ? FString() : FPaths::Combine(Directory, TEXT("lobby.json"));
}

const TCHAR* AcLobbyStore::EmulatorKey(EAcLobbyEmulator Emulator)
{
	return Emulator == EAcLobbyEmulator::Gdle ? TEXT("GDLE") : TEXT("ACE");
}

bool AcLobbyStore::ParseEmulator(const FString& Text, EAcLobbyEmulator& OutEmulator)
{
	const FString Key = Text.TrimStartAndEnd();
	if (Key.Equals(TEXT("ACE"), ESearchCase::IgnoreCase))
	{
		OutEmulator = EAcLobbyEmulator::Ace;
		return true;
	}
	if (Key.Equals(TEXT("GDLE"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("GDL"), ESearchCase::IgnoreCase))
	{
		OutEmulator = EAcLobbyEmulator::Gdle;
		return true;
	}
	return false;
}

bool AcLobbyStore::IsValidHost(const FString& Host)
{
	if (Host.IsEmpty() || Host.Len() > 253 || Host.StartsWith(TEXT(".")) || Host.StartsWith(TEXT("-")) ||
		Host.EndsWith(TEXT(".")) || Host.EndsWith(TEXT("-")) || Host.Contains(TEXT("..")))
	{
		return false;
	}
	for (const TCHAR Character : Host)
	{
		const bool bAllowed = (Character >= TEXT('a') && Character <= TEXT('z')) ||
			(Character >= TEXT('A') && Character <= TEXT('Z')) || (Character >= TEXT('0') && Character <= TEXT('9')) ||
			Character == TEXT('.') || Character == TEXT('-');
		if (!bAllowed)
		{
			return false;
		}
	}
	return true;
}

bool AcLobbyStore::IsValidPort(int32 Port)
{
	return Port >= 1 && Port <= 65535;
}

bool AcLobbyStore::IsOfferableLink(const FString& Url)
{
	int32 SchemeLength = 0;
	if (Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase))
	{
		SchemeLength = 8;
	}
	else if (Url.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase))
	{
		SchemeLength = 7;
	}
	if (SchemeLength == 0 || Url.Len() <= SchemeLength || Url.Len() > 512)
	{
		return false;
	}
	// Nothing a shell or the URL launcher could read as more than one URL.
	for (const TCHAR Character : Url)
	{
		if (Character <= 0x20 || Character >= 0x7F || Character == TEXT('"') || Character == TEXT('<') ||
			Character == TEXT('>') || Character == TEXT('\\') || Character == TEXT('^') ||
			Character == TEXT('`') || Character == TEXT('{') || Character == TEXT('}') || Character == TEXT('|'))
		{
			return false;
		}
	}
	const TCHAR HostStart = Url[SchemeLength];
	return HostStart != TEXT('/') && HostStart != TEXT('?') && HostStart != TEXT('#');
}

FString AcLobbyStore::NewId()
{
	return FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
}

bool AcLobbyStore::IsValidId(const FString& Id)
{
	FGuid Parsed;
	return Id.Len() == 36 && FGuid::ParseExact(Id, EGuidFormats::DigitsWithHyphens, Parsed) && Parsed.IsValid();
}

static FString AcLobbyReadText(const FJsonObject& Object, const TCHAR* Field)
{
	FString Value;
	Object.TryGetStringField(Field, Value);
	Value.TrimStartAndEndInline();
	return Value.Left(AcLobbyMaxTextLength);
}

static bool AcLobbyReadServer(const FJsonObject& Object, FAcLobbyServer& OutServer)
{
	OutServer.Id = AcLobbyReadText(Object, TEXT("id")).ToLower();
	OutServer.Name = AcLobbyReadText(Object, TEXT("name"));
	OutServer.Host = AcLobbyReadText(Object, TEXT("host"));
	OutServer.Description = AcLobbyReadText(Object, TEXT("description"));
	OutServer.WebsiteUrl = AcLobbyReadText(Object, TEXT("website_url"));
	OutServer.DiscordUrl = AcLobbyReadText(Object, TEXT("discord_url"));
	OutServer.DatFolderId = AcLobbyReadText(Object, TEXT("dat_folder"));
	double Port = 0.0;
	Object.TryGetNumberField(TEXT("port"), Port);
	OutServer.Port = static_cast<double>(static_cast<int32>(Port)) == Port ? static_cast<int32>(Port) : 0;
	if (!OutServer.WebsiteUrl.IsEmpty() && !AcLobbyStore::IsOfferableLink(OutServer.WebsiteUrl))
	{
		OutServer.WebsiteUrl.Reset();
	}
	if (!OutServer.DiscordUrl.IsEmpty() && !AcLobbyStore::IsOfferableLink(OutServer.DiscordUrl))
	{
		OutServer.DiscordUrl.Reset();
	}
	return AcLobbyStore::IsValidId(OutServer.Id) && !OutServer.Name.IsEmpty() &&
		AcLobbyStore::IsValidHost(OutServer.Host) && AcLobbyStore::IsValidPort(OutServer.Port) &&
		AcLobbyStore::ParseEmulator(AcLobbyReadText(Object, TEXT("emulator")), OutServer.Emulator);
}

static bool AcLobbyReadAccount(const FJsonObject& Object, FAcLobbyAccount& OutAccount)
{
	OutAccount.Id = AcLobbyReadText(Object, TEXT("id")).ToLower();
	OutAccount.Alias = AcLobbyReadText(Object, TEXT("alias"));
	OutAccount.UserName = AcLobbyReadText(Object, TEXT("user_name"));
	return AcLobbyStore::IsValidId(OutAccount.Id) && !OutAccount.UserName.IsEmpty();
}

bool AcLobbyStore::Load(const FString& Path, FAcLobbyState& OutState, FString& OutDiagnostic)
{
	OutState = FAcLobbyState();
	OutDiagnostic.Reset();
	if (Path.IsEmpty() || !FPaths::FileExists(Path))
	{
		return true;
	}
	const int64 Size = IFileManager::Get().FileSize(*Path);
	FString Text;
	TSharedPtr<FJsonObject> Root;
	bool bParsed = false;
	if (Size >= 0 && Size <= AcLobbyMaxStateBytes && FFileHelper::LoadFileToString(Text, *Path))
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		bParsed = FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid();
	}
	if (!bParsed)
	{
		OutDiagnostic = TEXT("lobby.json is not a lobby document; it was set aside as lobby.json.unreadable");
		IFileManager::Get().Copy(*(Path + TEXT(".unreadable")), *Path, true);
		return false;
	}
	TSet<FString> ServerIds;
	const TArray<TSharedPtr<FJsonValue>>* Servers = nullptr;
	if (Root->TryGetArrayField(TEXT("servers"), Servers))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Servers)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FAcLobbyServer Server;
			if (Value.IsValid() && Value->TryGetObject(Object) && Object && AcLobbyReadServer(**Object, Server) &&
				!ServerIds.Contains(Server.Id))
			{
				ServerIds.Add(Server.Id);
				OutState.Servers.Add(MoveTemp(Server));
			}
		}
	}
	TSet<FString> AccountIds;
	const TArray<TSharedPtr<FJsonValue>>* Accounts = nullptr;
	if (Root->TryGetArrayField(TEXT("accounts"), Accounts))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Accounts)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FAcLobbyAccount Account;
			if (Value.IsValid() && Value->TryGetObject(Object) && Object && AcLobbyReadAccount(**Object, Account) &&
				!AccountIds.Contains(Account.Id))
			{
				AccountIds.Add(Account.Id);
				OutState.Accounts.Add(MoveTemp(Account));
			}
		}
	}
	OutState.LastServerId = AcLobbyReadText(*Root, TEXT("last_server_id")).ToLower();
	OutState.LastAccountId = AcLobbyReadText(*Root, TEXT("last_account_id")).ToLower();
	Root->TryGetBoolField(TEXT("load_decal"), OutState.bLoadDecal);
	Root->TryGetBoolField(TEXT("load_rynth_core"), OutState.bLoadRynthCore);
	if (!OutState.FindServer(OutState.LastServerId))
	{
		OutState.LastServerId.Reset();
	}
	if (!OutState.FindAccount(OutState.LastAccountId))
	{
		OutState.LastAccountId.Reset();
	}
	return true;
}

bool AcLobbyStore::Save(const FString& Path, const FAcLobbyState& State, FString& OutDiagnostic)
{
	OutDiagnostic.Reset();
	if (Path.IsEmpty())
	{
		OutDiagnostic = TEXT("no place to save the lobby (LOCALAPPDATA is unset)");
		return false;
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	TArray<TSharedPtr<FJsonValue>> Servers;
	for (const FAcLobbyServer& Server : State.Servers)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Server.Id);
		Object->SetStringField(TEXT("name"), Server.Name);
		Object->SetStringField(TEXT("host"), Server.Host);
		Object->SetNumberField(TEXT("port"), Server.Port);
		Object->SetStringField(TEXT("emulator"), EmulatorKey(Server.Emulator));
		Object->SetStringField(TEXT("description"), Server.Description);
		Object->SetStringField(TEXT("website_url"), Server.WebsiteUrl);
		Object->SetStringField(TEXT("discord_url"), Server.DiscordUrl);
		if (!Server.DatFolderId.IsEmpty())
		{
			Object->SetStringField(TEXT("dat_folder"), Server.DatFolderId);
		}
		Servers.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("servers"), Servers);
	TArray<TSharedPtr<FJsonValue>> Accounts;
	for (const FAcLobbyAccount& Account : State.Accounts)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Account.Id);
		Object->SetStringField(TEXT("alias"), Account.Alias);
		Object->SetStringField(TEXT("user_name"), Account.UserName);
		Accounts.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("accounts"), Accounts);
	Root->SetStringField(TEXT("last_server_id"), State.LastServerId);
	Root->SetStringField(TEXT("last_account_id"), State.LastAccountId);
	Root->SetBoolField(TEXT("load_decal"), State.bLoadDecal);
	Root->SetBoolField(TEXT("load_rynth_core"), State.bLoadRynthCore);
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		OutDiagnostic = TEXT("the lobby could not be serialized");
		return false;
	}
	FTCHARToUTF8 Utf8(*Text);
	const AcUtil::EAcAtomicWriteResult Result = AcUtil::AcWriteFileAtomically(
		Path, TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
	if (Result != AcUtil::EAcAtomicWriteResult::Written)
	{
		OutDiagnostic = Result == AcUtil::EAcAtomicWriteResult::DirectoryFailed
			? TEXT("the lobby folder could not be created") : TEXT("lobby.json could not be written");
		return false;
	}
	return true;
}

bool AcLobbyStore::ReadSavedLoadDecal()
{
	FAcLobbyState State;
	FString Diagnostic;
	return Load(StatePath(DefaultDirectory()), State, Diagnostic) && State.bLoadDecal;
}

bool AcLobbyStore::WriteSavedLoadDecal(bool bLoad)
{
	const FString Path = StatePath(DefaultDirectory());
	FAcLobbyState State;
	FString Diagnostic;
	if (Path.IsEmpty() || !Load(Path, State, Diagnostic))
	{
		return false;
	}
	if (State.bLoadDecal == bLoad)
	{
		return true;
	}
	State.bLoadDecal = bLoad;
	return Save(Path, State, Diagnostic);
}

#if PLATFORM_WINDOWS
FString AcLobbyStore::FindDecalInject()
{
	HKEY Key = nullptr;
	// The 32-bit view whatever this process's bitness: Decal is 32-bit and registers there.
	if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, TEXT("SOFTWARE\\Decal\\Agent"), 0, KEY_QUERY_VALUE | KEY_WOW64_32KEY,
		&Key) != ERROR_SUCCESS)
	{
		return FString();
	}
	TCHAR AgentPath[MAX_PATH] = {};
	DWORD Size = sizeof(AgentPath);
	const LSTATUS Status = ::RegGetValueW(Key, nullptr, TEXT("AgentPath"), RRF_RT_REG_SZ, nullptr, AgentPath, &Size);
	::RegCloseKey(Key);
	if (Status != ERROR_SUCCESS || AgentPath[0] == TEXT('\0'))
	{
		return FString();
	}
	const FString Inject = FPaths::Combine(FString(AgentPath), TEXT("Inject.dll"));
	return FPaths::FileExists(Inject) ? Inject : FString();
}
#else
FString AcLobbyStore::FindDecalInject()
{
	return FString();
}
#endif

FString AcLobbyCredentials::TargetName(const FString& AccountId)
{
	FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	const FString LegacyRoot = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA")), TEXT("Mattekar"));
	if (InstallRoot.IsEmpty() || FPaths::IsSamePath(InstallRoot, LegacyRoot))
	{
		// Existing players keep the credentials stored for their legacy root.
		return FString::Printf(TEXT("Mattekar/Login/%s"), *AccountId);
	}
	FPaths::NormalizeDirectoryName(InstallRoot);
	InstallRoot.ToLowerInline();
	const FTCHARToUTF8 Encoded(*InstallRoot);
	const FSHAHash InstallHash = FSHA1::HashBuffer(Encoded.Get(), Encoded.Length());
	return FString::Printf(TEXT("Mattekar/Login/%s/%s"), *InstallHash.ToString(), *AccountId);
}

void AcLobbyCredentials::Scrub(FString& Secret)
{
	TArray<TCHAR, FString::AllocatorType>& Characters = Secret.GetCharArray();
	if (Characters.Num() > 0)
	{
		FPlatformMemory::Memzero(Characters.GetData(), Characters.Num() * sizeof(TCHAR));
	}
	Secret.Empty();
}

#if PLATFORM_WINDOWS
bool AcLobbyCredentials::Write(const FString& AccountId, const FString& UserName, const FString& Password)
{
	if (!AcLobbyStore::IsValidId(AccountId))
	{
		return false;
	}
	FString Target = TargetName(AccountId);
	FString User = UserName;
	CREDENTIALW Credential{};
	Credential.Type = CRED_TYPE_GENERIC;
	Credential.TargetName = const_cast<LPWSTR>(*Target);
	Credential.UserName = const_cast<LPWSTR>(*User);
	Credential.CredentialBlobSize = static_cast<DWORD>(Password.Len() * sizeof(TCHAR));
	Credential.CredentialBlob = Password.Len() > 0
		? reinterpret_cast<LPBYTE>(const_cast<TCHAR*>(*Password)) : nullptr;
	Credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
	if (!::CredWriteW(&Credential, 0))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: the account's password could not be saved (error %lu)"),
			static_cast<unsigned long>(::GetLastError()));
		return false;
	}
	return true;
}

static bool ReadLobbyCredential(const FString& Target, FString& OutPassword, FString* OutAccount)
{
	AcLobbyCredentials::Scrub(OutPassword);
	PCREDENTIALW Credential = nullptr;
	if (!::CredReadW(*Target, CRED_TYPE_GENERIC, 0, &Credential) || !Credential)
	{
		return false;
	}
	const int32 Length = static_cast<int32>(Credential->CredentialBlobSize / sizeof(TCHAR));
	if (Length > 0 && Credential->CredentialBlob)
	{
		OutPassword = FString(Length, reinterpret_cast<const TCHAR*>(Credential->CredentialBlob));
		FPlatformMemory::Memzero(Credential->CredentialBlob, Credential->CredentialBlobSize);
	}
	if (OutAccount && Credential->UserName)
	{
		*OutAccount = Credential->UserName;
	}
	::CredFree(Credential);
	return !OutPassword.IsEmpty();
}

bool AcLobbyCredentials::Read(const FString& AccountId, FString& OutPassword)
{
	if (!AcLobbyStore::IsValidId(AccountId))
	{
		Scrub(OutPassword);
		return false;
	}
	return ReadLobbyCredential(TargetName(AccountId), OutPassword, nullptr);
}

bool AcLobbyCredentials::ReadDeveloperProfile(const FString& Profile, FString& OutAccount, FString& OutPassword)
{
	return ReadLobbyCredential(TEXT("Mattekar/ac/") + Profile, OutPassword, &OutAccount);
}

bool AcLobbyCredentials::Delete(const FString& AccountId)
{
	if (!AcLobbyStore::IsValidId(AccountId))
	{
		return false;
	}
	return ::CredDeleteW(*TargetName(AccountId), CRED_TYPE_GENERIC, 0) || ::GetLastError() == ERROR_NOT_FOUND;
}
#else
bool AcLobbyCredentials::Write(const FString&, const FString&, const FString&)
{
	return false;
}

bool AcLobbyCredentials::Read(const FString&, FString& OutPassword)
{
	Scrub(OutPassword);
	return false;
}

bool AcLobbyCredentials::ReadDeveloperProfile(const FString&, FString&, FString& OutPassword)
{
	Scrub(OutPassword);
	return false;
}

bool AcLobbyCredentials::Delete(const FString&)
{
	return true;
}
#endif

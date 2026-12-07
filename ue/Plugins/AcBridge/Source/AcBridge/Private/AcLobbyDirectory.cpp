#include "AcLobbyDirectory.h"

#include "Misc/Paths.h"
#include "XmlFile.h"
#include "XmlNode.h"

/** More entries than this is not the community list. */
static constexpr int32 AcLobbyDirectoryMaxEntries = 1000;

const TCHAR* AcLobbyDirectory::SourceUrl()
{
	return TEXT("https://raw.githubusercontent.com/acresources/serverslist/master/Servers.xml");
}

FString AcLobbyDirectory::CachePath(const FString& Directory)
{
	return Directory.IsEmpty() ? FString() : FPaths::Combine(Directory, TEXT("Servers.xml"));
}

/** The node's text with the five predefined entities decoded (XmlParser leaves element content as written). */
static FString AcLobbyDirectoryText(const FXmlNode& Item, const TCHAR* Tag, int32 MaxLength)
{
	const FXmlNode* Child = Item.FindChildNode(Tag);
	if (!Child)
	{
		return FString();
	}
	FString Text = Child->GetContent();
	Text.ReplaceInline(TEXT("&lt;"), TEXT("<"), ESearchCase::CaseSensitive);
	Text.ReplaceInline(TEXT("&gt;"), TEXT(">"), ESearchCase::CaseSensitive);
	Text.ReplaceInline(TEXT("&quot;"), TEXT("\""), ESearchCase::CaseSensitive);
	Text.ReplaceInline(TEXT("&apos;"), TEXT("'"), ESearchCase::CaseSensitive);
	Text.ReplaceInline(TEXT("&amp;"), TEXT("&"), ESearchCase::CaseSensitive);
	// One line of plain text: control characters (a tab, a stray newline) read as spaces.
	for (TCHAR& Character : Text)
	{
		if (Character < 0x20 || Character == 0x7F)
		{
			Character = TEXT(' ');
		}
	}
	Text.TrimStartAndEndInline();
	return Text.Left(MaxLength);
}

bool AcLobbyDirectory::Parse(const FString& Xml, TArray<FAcLobbyDirectoryEntry>& OutEntries, FString& OutError)
{
	OutEntries.Reset();
	OutError.Reset();
	if (Xml.IsEmpty() || Xml.Len() > MaxBytes)
	{
		OutError = TEXT("the server list is empty or too large");
		return false;
	}
	// A byte order mark ahead of the prolog would hide the prolog from the parser.
	const FString Body = Xml[0] == static_cast<TCHAR>(0xFEFF) ? Xml.Mid(1) : Xml;
	FXmlFile File;
	if (!File.LoadFile(Body, EConstructMethod::ConstructFromBuffer) || !File.IsValid())
	{
		OutError = FString::Printf(TEXT("the server list is not XML (%s)"), *File.GetLastError());
		return false;
	}
	const FXmlNode* Root = File.GetRootNode();
	if (!Root || Root->GetTag() != TEXT("ArrayOfServerItem"))
	{
		OutError = TEXT("the server list is not an ArrayOfServerItem document");
		return false;
	}
	TSet<FString> Endpoints;
	for (const FXmlNode* Item : Root->GetChildrenNodes())
	{
		if (!Item || Item->GetTag() != TEXT("ServerItem"))
		{
			continue;
		}
		if (OutEntries.Num() >= AcLobbyDirectoryMaxEntries)
		{
			break;
		}
		FAcLobbyDirectoryEntry Entry;
		Entry.Id = AcLobbyDirectoryText(*Item, TEXT("id"), 64);
		Entry.Name = AcLobbyDirectoryText(*Item, TEXT("name"), 80);
		Entry.Description = AcLobbyDirectoryText(*Item, TEXT("description"), 600);
		Entry.Host = AcLobbyDirectoryText(*Item, TEXT("server_host"), 253);
		Entry.Type = AcLobbyDirectoryText(*Item, TEXT("type"), 32);
		Entry.Status = AcLobbyDirectoryText(*Item, TEXT("status"), 32);
		Entry.WebsiteUrl = AcLobbyDirectoryText(*Item, TEXT("website_url"), 512);
		Entry.DiscordUrl = AcLobbyDirectoryText(*Item, TEXT("discord_url"), 512);
		const FString PortText = AcLobbyDirectoryText(*Item, TEXT("server_port"), 8);
		Entry.Port = PortText.IsNumeric() && !PortText.Contains(TEXT(".")) && !PortText.StartsWith(TEXT("-"))
			? FCString::Atoi(*PortText) : 0;
		if (Entry.Name.IsEmpty() || !AcLobbyStore::IsValidHost(Entry.Host) || !AcLobbyStore::IsValidPort(Entry.Port) ||
			!AcLobbyStore::ParseEmulator(AcLobbyDirectoryText(*Item, TEXT("emu"), 16), Entry.Emulator))
		{
			continue;
		}
		const FString Endpoint = FString::Printf(TEXT("%s:%d"), *Entry.Host.ToLower(), Entry.Port);
		if (Endpoints.Contains(Endpoint))
		{
			continue;
		}
		Endpoints.Add(Endpoint);
		if (!AcLobbyStore::IsOfferableLink(Entry.WebsiteUrl))
		{
			Entry.WebsiteUrl.Reset();
		}
		if (!AcLobbyStore::IsOfferableLink(Entry.DiscordUrl))
		{
			Entry.DiscordUrl.Reset();
		}
		OutEntries.Add(MoveTemp(Entry));
	}
	return true;
}

FAcLobbyServer AcLobbyDirectory::ToSavedServer(const FAcLobbyDirectoryEntry& Entry)
{
	FAcLobbyServer Server;
	Server.Id = AcLobbyStore::NewId();
	Server.Name = Entry.Name;
	Server.Host = Entry.Host;
	Server.Port = Entry.Port;
	Server.Emulator = Entry.Emulator;
	Server.Description = Entry.Description;
	Server.WebsiteUrl = Entry.WebsiteUrl;
	Server.DiscordUrl = Entry.DiscordUrl;
	return Server;
}

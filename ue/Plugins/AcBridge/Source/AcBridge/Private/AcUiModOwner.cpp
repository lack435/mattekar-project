#include "AcUiModOwner.h"

#include "Interfaces/IPluginManager.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

FString AcUiModOwner::FindModName(const UObject* Owner)
{
	const UPackage* Package = IsValid(Owner) ? Owner->GetClass()->GetPackage() : nullptr;
	FString PackageName = Package ? Package->GetName() : FString();
	if (!PackageName.RemoveFromStart(TEXT("/")))
	{
		return FString();
	}
	FString MountPoint;
	if (!PackageName.Split(TEXT("/"), &MountPoint, nullptr))
	{
		MountPoint = PackageName;
	}
	for (const TCHAR* Own : {TEXT("Game"), TEXT("Engine"), TEXT("Script"), TEXT("Temp"), TEXT("Memory")})
	{
		if (MountPoint.Equals(Own, ESearchCase::IgnoreCase))
		{
			return FString();
		}
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(MountPoint);
	return Plugin ? Plugin->GetName() : MountPoint;
}

FString AcUiModOwner::MakeFolderName(const UObject* Owner)
{
	FString Name = FindModName(Owner);
	if (Name.IsEmpty() && IsValid(Owner))
	{
		Name = Owner->GetClass()->GetName();
		Name.RemoveFromEnd(TEXT("_C"));
	}
	Name.LeftInline(64);
	for (TCHAR& Character : Name)
	{
		const bool bPlain = Character < 0x80 && (FChar::IsAlnum(Character) || Character == TEXT('_') || Character == TEXT('-'));
		Character = bPlain ? Character : TEXT('_');
	}
	return Name;
}

#include "AcOlthoiHiveStyle.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

/** Editor-only import keeps the runtime data model out of the Blueprint API. */
class FAcOlthoiHiveImporter
{
	static FVector Vector(const FJsonObject& Object, const TCHAR* Key)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
		if (!Object.TryGetArrayField(Key,Values) || Values->Num()!=3) { return FVector::ZeroVector; }
		return FVector((*Values)[0]->AsNumber(),(*Values)[1]->AsNumber(),(*Values)[2]->AsNumber());
	}
	static float Number(const FJsonObject& Object, const TCHAR* Key, double Default=0)
	{
		double Value=Default; Object.TryGetNumberField(Key,Value); return static_cast<float>(Value);
	}
public:
	static void Import(const TArray<FString>& Arguments)
	{
		if (Arguments.Num()!=1) { UE_LOG(LogTemp,Error,TEXT("Olthoi style import needs one modules JSON path")); return; }
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text,*Arguments[0]) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root)
		{
			UE_LOG(LogTemp,Error,TEXT("Cannot read Olthoi style JSON: %s"),*Arguments[0]); return;
		}
		const TSharedPtr<FJsonObject>* Groups=nullptr;
		if (!Root->TryGetObjectField(TEXT("groups"),Groups)) { UE_LOG(LogTemp,Error,TEXT("Olthoi style JSON has no groups")); return; }
		const FString Folder=TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/");
		const FString Path=Folder+TEXT("DA_HiveStyle");
		UAcOlthoiHiveStyle* Candidate=NewObject<UAcOlthoiHiveStyle>(GetTransientPackage());
		TArray<FAcOlthoiHiveGroup> Imported;
		for (const TPair<FString,TSharedPtr<FJsonValue>>& Entry : (*Groups)->Values)
		{
			const FJsonObject& Data=*Entry.Value->AsObject();
			FAcOlthoiHiveGroup& Group=Imported.AddDefaulted_GetRef(); Group.Name=FName(*Entry.Key);
			for (const TSharedPtr<FJsonValue>& Value : Data.GetArrayField(TEXT("pieces")))
			{
				const FJsonObject& Part=*Value->AsObject();
				FAcOlthoiHivePiece& Piece=Group.Pieces.AddDefaulted_GetRef(); Piece.Name=FName(*Part.GetStringField(TEXT("name")));
				Piece.Mesh=LoadObject<UStaticMesh>(nullptr,*(Folder+TEXT("SM_")+Piece.Name.ToString()));
				Piece.bArchitecture=Part.GetBoolField(TEXT("architecture"));
				Piece.Transform=FTransform(FQuat::Identity,Vector(Part,TEXT("translation")),FVector(Number(Part,TEXT("scale"),1)));
				const TSharedPtr<FJsonObject>* Parameters=nullptr;
				if (Part.TryGetObjectField(TEXT("parameters"),Parameters))
				{
					for (const TPair<FString,TSharedPtr<FJsonValue>>& Parameter : (*Parameters)->Values)
					{
						if (Parameter.Value->Type==EJson::Number) { Piece.Scalars.Add(FName(*Parameter.Key),static_cast<float>(Parameter.Value->AsNumber())); }
						else if (Parameter.Value->Type==EJson::Array)
						{
							const FVector Colour=Vector(**Parameters,*Parameter.Key);
							Piece.Vectors.Add(FName(*Parameter.Key),FLinearColor(Colour.X,Colour.Y,Colour.Z,1));
						}
					}
				}
			}
			for (const TSharedPtr<FJsonValue>& Value : Data.GetArrayField(TEXT("lights")))
			{
				const FJsonObject& Spec=*Value->AsObject();
				FAcOlthoiHiveLight& Light=Group.Lights.AddDefaulted_GetRef();
				const FName Name(*Spec.GetStringField(TEXT("piece")));
				Light.Piece=Group.Pieces.IndexOfByPredicate([Name](const FAcOlthoiHivePiece& Piece) { return Piece.Name==Name; });
				Light.Position=Vector(Spec,TEXT("position")); Light.Target=Vector(Spec,TEXT("target"));
				Light.bSpot=Spec.GetField<EJson::None>(TEXT("target"))->Type==EJson::Array;
				const FVector Colour=Vector(Spec,TEXT("colour")); Light.Colour=FLinearColor(Colour.X,Colour.Y,Colour.Z,1);
				Light.Radius=Number(Spec,TEXT("radius")); Light.Strength=Number(Spec,TEXT("strength"));
				Light.Glow=Number(Spec,TEXT("glow")); Light.MotionIndex=static_cast<int32>(Number(Spec,TEXT("motion"),-1));
				Light.Centre=Vector(Spec,TEXT("centre")); Light.DonorCentre=Vector(Spec,TEXT("donor_centre"));
				Light.DriverOffset=Vector(Spec,TEXT("driver_offset")); Light.Scale=Number(Spec,TEXT("scale"),1);
			}
			FString NativeFloor;
			if (Data.TryGetStringField(TEXT("native_floor"),NativeFloor))
			{
				Group.NativeFloor=LoadObject<UMaterialInterface>(nullptr,*(Folder+TEXT("M_")+Entry.Key+TEXT("_native_floor")));
			}
		}
		Candidate->Groups=MoveTemp(Imported);
		Candidate->Hidden=LoadObject<UMaterialInterface>(nullptr,*(Folder+TEXT("M_NativeHidden")));
		if (!Candidate->IsComplete()) { UE_LOG(LogTemp,Error,TEXT("Olthoi style import incomplete; keeping the previous style")); return; }
		UPackage* Package=CreatePackage(*Path);
		UAcOlthoiHiveStyle* Style=LoadObject<UAcOlthoiHiveStyle>(nullptr,*(Path+TEXT(".DA_HiveStyle")));
		const bool bNew=!Style;
		if (!Style) { Style=NewObject<UAcOlthoiHiveStyle>(Package,TEXT("DA_HiveStyle"),RF_Public|RF_Standalone); }
		Style->Modify(); Style->Groups=MoveTemp(Candidate->Groups); Style->Hidden=Candidate->Hidden;
		if (bNew) { FAssetRegistryModule::AssetCreated(Style); }
		Package->MarkPackageDirty();
		FSavePackageArgs Save; Save.TopLevelFlags=RF_Public|RF_Standalone; Save.SaveFlags=SAVE_NoError;
		const FString Filename=FPackageName::LongPackageNameToFilename(Path,FPackageName::GetAssetPackageExtension());
		if (!UPackage::SavePackage(Package,Style,*Filename,Save)) { UE_LOG(LogTemp,Error,TEXT("Cannot save Olthoi style")); }
	}
};

static FAutoConsoleCommand ImportOlthoiHiveStyle(TEXT("ac.Olthoi.ImportStyle"),
	TEXT("Import the original hive modules JSON as a saved style (editor only)."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&FAcOlthoiHiveImporter::Import));

#include "AcAluvianPlaster.h"
#include "AcTownDecorationAssets.h"

const TCHAR* AcAluvianPlaster::MaterialPath(ELayout Layout)
{
	switch (Layout)
	{
	case ELayout::Panel: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Panel");
	case ELayout::Gable: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Gable");
	case ELayout::Infill: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Infill");
	case ELayout::TavernGable: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_TavernGable");
	case ELayout::Wall: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Wall");
	case ELayout::FramedCap: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_FramedCap");
	case ELayout::FramedCross: return TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_FramedCross");
	}
	return nullptr;
}

const TCHAR* AcAluvianPlaster::NativeSurfacePath(uint32 Surface)
{
	switch (Surface)
	{
	case 0x0800074E: case 0x080007E2: case 0x080007E5: return MaterialPath(ELayout::Panel);
	case 0x080007E3: return MaterialPath(ELayout::Gable);
	case 0x080007D6: return MaterialPath(ELayout::FramedCap);
	case 0x08000B21: return MaterialPath(ELayout::FramedCross);
	default: return nullptr;
	}
}

TArray<FSoftObjectPath> AcAluvianPlaster::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (ELayout Layout : {ELayout::Panel, ELayout::Gable, ELayout::Infill, ELayout::TavernGable,
		ELayout::Wall, ELayout::FramedCap, ELayout::FramedCross})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(MaterialPath(Layout)));
	}
	return Result;
}

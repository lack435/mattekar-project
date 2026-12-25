#include "AcCharacterSceneStranger.h"

#include "AcCharacterLooks.h"
#include "Misc/AssertionMacros.h"

static constexpr uint32 StrangerId = 0x50000001u;

/** A look record (AcCharacterLooks): starter clothes and a hood, ids into the player's own DATs. */
static const TCHAR* const StrangerRecord =
	TEXT(R"({"version":1,"character":"0x50000001","name":"Stranger","level":1,"heritage":1,"gender":1,"last_played":0,)")
	TEXT(R"("body":{"setup":"0x02000001","weenie":4,"scale":1,"palette":"0x0400007E","subpalettes":[)")
	TEXT(R"(["0x04001FDB",192,64],["0x040002B7",0,192],["0x040004AF",256,64],["0x040005CD",512,128],)")
	TEXT(R"(["0x040005CD",320,192],["0x04000697",736,32],["0x040005CD",1920,80],)")
	TEXT(R"(["0x040005CD",2000,48],["0x040005CD",1280,64])")
	TEXT(R"(],"textures":[)")
	TEXT(R"([16,"0x05000098","0x050011FD"],[16,"0x0500024C","0x0500112F"],[16,"0x050002F5","0x05001177"],)")
	TEXT(R"([16,"0x0500025C","0x050011DB"],[5,"0x050003D8","0x050000A1"],[1,"0x050003D8","0x050000A1"],)")
	TEXT(R"([9,"0x050003D5","0x0500025F"],[9,"0x050003D4","0x0500025E"],[0,"0x05000BB0","0x0500025D"],)")
	TEXT(R"([0,"0x05000CBE","0x05000CEA"],[10,"0x050003DD","0x050002BE"],[13,"0x050003DD","0x050002BE"],)")
	TEXT(R"([11,"0x050003DB","0x0500140D"],[14,"0x050003DB","0x0500140D"],[16,"0x0500187E","0x0500187E"],)")
	TEXT(R"([2,"0x050003DA","0x050003CB"],[6,"0x050003DA","0x050003CB"],[3,"0x05000CC0","0x050003CE"],)")
	TEXT(R"([7,"0x05000CC0","0x050003CE"],[4,"0x050003DC","0x050003CE"],[8,"0x050003DC","0x050003CE"])")
	TEXT(R"(],"parts":[)")
	TEXT(R"([5,"0x010011FB"],[1,"0x0100120C"],[9,"0x01000054"],[0,"0x0100004E"],[10,"0x01000055"],[13,"0x01000057"],)")
	TEXT(R"([11,"0x01000056"],[14,"0x01000059"],[16,"0x01001A13"],[2,"0x0100122A"],[6,"0x01001228"],)")
	TEXT(R"([3,"0x01001211"],[7,"0x01001210"],[4,"0x0100120E"],[8,"0x0100120F"],[12,"0x01000058"],[15,"0x0100005B"],)")
	TEXT(R"([17,"0x010001EC"],[18,"0x010001EC"],[19,"0x010001EC"],[20,"0x010001EC"],[21,"0x010001EC"],)")
	TEXT(R"([22,"0x010001EC"],[23,"0x010001EC"],[24,"0x010001EC"],[25,"0x010001EC"],[26,"0x010001EC"],)")
	TEXT(R"([27,"0x010001EC"],[28,"0x010001EC"],[29,"0x010001EC"],[30,"0x010001EC"],[31,"0x010001EC"],)")
	TEXT(R"([32,"0x010001EC"],[33,"0x010001EC"])")
	TEXT(R"(]},"held":[]})");

const FAcCharacterLook& AcCharacterSceneStranger::GetLook()
{
	static const FAcCharacterLook Look = []
	{
		FAcCharacterLook Read;
		ensure(AcCharacterLooks::Decode(StrangerRecord, StrangerId, Read));
		return Read;
	}();
	return Look;
}

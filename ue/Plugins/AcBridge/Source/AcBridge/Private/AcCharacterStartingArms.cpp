#include "AcCharacterStartingArms.h"

#include "AcCharacterLooks.h"
#include "AcCore/AcStartingGear.h"
#include "Misc/AssertionMacros.h"

/** All of a new character's arms as a look record (AcCharacterLooks) lists what is held, each as an ACE server dressed
 *  it: ids into the player's own DATs. */
static const TCHAR* const ArmsRecord =
	TEXT("[")
	TEXT(R"({"location":3,"placement":6,"setup":"0x02000162","weenie":93,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[[0,"0x05000FD9","0x05000FD6"]],"parts":[[0,)")
	TEXT(R"("0x01000450"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000E49","weenie":12739,"scale":1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000125","weenie":12740,"scale":1.2,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":2,"placement":3,"setup":"0x02000129","weenie":12741,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BF6",0,2048]],"textures":[],"parts":[[0,"0x010001EC"],[1,"0x010001EC"],[2,)")
	TEXT(R"("0x0100086A"],[3,"0x01000869"],[4,"0x01000866"],[5,"0x01000865"],[6,"0x01000867"],[7,"0x01000863"],[8,)")
	TEXT(R"("0x01000864"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200061D","weenie":12742,"scale":0.8,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BF6",0,2048]],"textures":[],"parts":[[0,"0x01001894"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02001449","weenie":12743,"scale":0.67,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200013A","weenie":12744,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BF6",0,2048]],"textures":[],"parts":[[0,"0x010002C3"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000144","weenie":12745,"scale":1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000BB9","weenie":12746,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[],"parts":[[0,"0x01002820"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000147","weenie":12747,"scale":1.1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000ED7","weenie":12748,"scale":1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[[0,"0x050020C3","0x050020C4"]],"parts":[[0,"0x01002D7C"]]},)")
	TEXT(R"({"location":2,"placement":3,"setup":"0x0200012D","weenie":12749,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BF6",0,2048]],"textures":[],"parts":[[0,"0x010008B0"],[1,"0x010008C6"],[2,)")
	TEXT(R"("0x010008B6"],[3,"0x010008B4"],[4,"0x010008C7"],[5,"0x01000913"],[6,"0x010008B9"],[7,"0x010001EC"],[8,)")
	TEXT(R"("0x010001EC"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000BBA","weenie":31715,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[],"parts":[[0,"0x01002821"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200012A","weenie":31716,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[],"parts":[[0,"0x010002A7"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000124","weenie":31717,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[],"parts":[[0,"0x0100029F"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200130B","weenie":41512,"scale":1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x020001FA","weenie":45533,"scale":1.2,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000127","weenie":45534,"scale":1.2,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000139","weenie":45537,"scale":1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200012F","weenie":45538,"scale":1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200013B","weenie":45541,"scale":1.2,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200012B","weenie":45542,"scale":1.25,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[],"parts":[[0,"0x010002A5"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000144","weenie":45545,"scale":1.2,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000144","weenie":45546,"scale":1,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BF6",0,2048]],"textures":[],"parts":[[0,"0x010002E3"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x020013C5","weenie":45549,"scale":0.67,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x0200013D","weenie":45550,"scale":0.67,"palette":"0x04000BEF",)")
	TEXT(R"("subpalettes":[["0x04000BEF",0,2048]],"textures":[],"parts":[[0,"0x010002D0"]]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000148","weenie":45553,"scale":1.1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02000146","weenie":45554,"scale":1.1,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x02001B43","weenie":45557,"scale":0.8,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]},)")
	TEXT(R"({"location":1,"placement":1,"setup":"0x020013CA","weenie":45558,"scale":0.8,"palette":"0x00000000",)")
	TEXT(R"("subpalettes":[],"textures":[],"parts":[]})")
	TEXT("]");

static const FAcNativeHeldLook* FindArm(uint32 WeenieClassId)
{
	static const TArray<FAcNativeHeldLook> Record = []
	{
		TArray<FAcNativeHeldLook> Read;
		ensure(AcCharacterLooks::DecodeHeld(ArmsRecord, Read));
		return Read;
	}();
	return Record.FindByPredicate(
		[WeenieClassId](const FAcNativeHeldLook& Item) { return Item.Object.WeenieClassId == WeenieClassId; });
}

TArray<FAcNativeHeldLook> AcCharacterStartingArms::MakeHeld(const AcCore::FStartingArms& Arms)
{
	TArray<FAcNativeHeldLook> Held;
	for (const uint32 WeenieClassId : {Arms.WeaponClassId, Arms.bShield ? AcCore::StartingShieldClassId : Arms.AmmunitionClassId})
	{
		const FAcNativeHeldLook* const Item = WeenieClassId != 0u ? FindArm(WeenieClassId) : nullptr;
		if (Item)
		{
			Held.Add(*Item);
		}
	}
	return Held;
}

# Social Systems RE Reference

Fellowship, allegiance hierarchy, and chat interface structs and functions.

Source: `Chorizite.NativeClientBootstrapper/AcClient/Fellow.cs`, `Chorizite.NativeClientBootstrapper/AcClient/Allegiance.cs`, `Chorizite.NativeClientBootstrapper/AcClient/ChatInterface.cs`

---

## Structs

### ClientFellowshipSystem

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | ClientSystem | ClientSystem | base |
| 1 | m_cTurbineRefCount | Turbine_RefCount | Turbine_RefCount | embedded |
| 2 | m_pFellowship | CFellowship* | CFellowship* | ptr to active fellowship |

#### ClientFellowshipSystem Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0056A010 | 0x16A010 | thiscall | `void ClientFellowshipSystem::ClientFellowshipSystem()` |
| DeleteFellowship | 0x0056AB50 | 0x16AB50 | thiscall | `void ClientFellowshipSystem::DeleteFellowship()` |
| GetFellowshipSystem | 0x00569E30 | 0x169E30 | cdecl | `ClientFellowshipSystem* ClientFellowshipSystem::GetFellowshipSystem()` |
| Handle_Fellowship__Dismiss | 0x0056ACB0 | 0x16ACB0 | thiscall | `unsigned int ClientFellowshipSystem::Handle_Fellowship__Dismiss(unsigned int dismissed)` |
| Handle_Fellowship__FullUpdate | 0x0056A160 | 0x16A160 | thiscall | `unsigned int ClientFellowshipSystem::Handle_Fellowship__FullUpdate(CFellowship* fellowship)` |
| Handle_Fellowship__Quit | 0x0056AC30 | 0x16AC30 | thiscall | `unsigned int ClientFellowshipSystem::Handle_Fellowship__Quit(unsigned int quitter)` |
| Handle_Fellowship__UpdateFellow | 0x00569E60 | 0x169E60 | thiscall | `unsigned int ClientFellowshipSystem::Handle_Fellowship__UpdateFellow(unsigned int id, Fellow* fellow, unsigned int updateType)` |
| IsFellow | 0x00569ED0 | 0x169ED0 | thiscall | `bool ClientFellowshipSystem::IsFellow(unsigned int i_iid)` |
| IsFellowshipLeader | 0x00569EF0 | 0x169EF0 | thiscall | `bool ClientFellowshipSystem::IsFellowshipLeader(unsigned int i_iid)` |
| OnEndCharacterSession | 0x00569E40 | 0x169E40 | thiscall | `void ClientFellowshipSystem::OnEndCharacterSession()` |
| OnShutdown | 0x0056ABF0 | 0x16ABF0 | thiscall | `void ClientFellowshipSystem::OnShutdown()` |
| QueryInterface | 0x00569F10 | 0x169F10 | thiscall | `TResult* ClientFellowshipSystem::QueryInterface(TResult* result, Turbine_GUID* i_rcInterface, void** o_ppvInterface)` |
| Release | 0x00569FE0 | 0x169FE0 | thiscall | `unsigned int ClientFellowshipSystem::Release()` |
| SelectNextFellow | 0x0056A290 | 0x16A290 | thiscall | `void ClientFellowshipSystem::SelectNextFellow()` |
| SelectPreviousFellow | 0x0056A360 | 0x16A360 | thiscall | `void ClientFellowshipSystem::SelectPreviousFellow()` |

Note: `Handle_Fellowship__Disband` is marked DEADBEEF (unverified); candidate .text addresses: 0x00569E70, 0x0056AC10.

#### ClientFellowshipSystem Globals

| name | VA | RVA | type |
|------|----|-----|------|
| s_pFellowshipSystem | 0x0087150C | 0x47150C | ClientFellowshipSystem** |

---

### CFellowship

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | Fellowship | Fellowship | base (expands inline) |

#### CFellowship Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0059B570 | 0x19B570 | thiscall | `void CFellowship::CFellowship()` |

---

### Fellowship

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _fellowship_table | PackableHashTable\<UInt32,Fellow\> | PackableHashTable\<unsigned int, Fellow\> | map of fellow IDs to Fellow data |
| 2 | _name | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | fellowship name |
| 3 | _leader | UInt32 | unsigned int | IID of leader |
| 4 | _share_xp | int | int | XP sharing flag |
| 5 | _even_xp_split | int | int | even split flag |
| 6 | _open_fellow | int | int | open recruitment flag |
| 7 | _locked | int | int | locked flag |
| 8 | _fellows_departed | PackableHashTable\<UInt32,UInt32\> | PackableHashTable\<unsigned int, unsigned int\> | departed member IIDs |

#### Fellowship Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor (copy) | 0x0056AAD0 | 0x16AAD0 | thiscall | `void Fellowship::Fellowship(Fellowship* __that)` |
| __Ctor | 0x005BA8E0 | 0x1BA8E0 | thiscall | `void Fellowship::Fellowship()` |
| operator= | 0x005BA960 | 0x1BA960 | thiscall | `Fellowship& Fellowship::operator=(Fellowship const&)` |
| AddFellow | 0x005BA5C0 | 0x1BA5C0 | thiscall | `int Fellowship::AddFellow(unsigned int fellow_id, Fellow* fellow)` |
| CalculateExperienceProportionSum | 0x005BA270 | 0x1BA270 | thiscall | `unsigned int Fellowship::CalculateExperienceProportionSum()` |
| GetFellow | 0x0048EDA0 | 0x08EDA0 | thiscall | `Fellow* Fellowship::GetFellow(unsigned int fellow)` |
| GetLeadersLevel | 0x005BA2F0 | 0x1BA2F0 | thiscall | `unsigned int Fellowship::GetLeadersLevel()` |
| GetNonLeaderFellowID | 0x005BA340 | 0x1BA340 | thiscall | `unsigned int Fellowship::GetNonLeaderFellowID()` |
| GetPackSize | 0x005BA4E0 | 0x1BA4E0 | thiscall | `unsigned int Fellowship::GetPackSize()` |
| HandleLockedRemoveFellow | 0x005BA3B0 | 0x1BA3B0 | thiscall | `void Fellowship::HandleLockedRemoveFellow(unsigned int fellow_id)` |
| InqFellow | 0x005BA210 | 0x1BA210 | thiscall | `int Fellowship::InqFellow(unsigned int fellow, Fellow* retval)` |
| IsFellow | 0x005BA1C0 | 0x1BA1C0 | thiscall | `int Fellowship::IsFellow(unsigned int fellow)` |
| IsFull | 0x005BA1B0 | 0x1BA1B0 | thiscall | `int Fellowship::IsFull()` |
| Pack | 0x005BA530 | 0x1BA530 | thiscall | `unsigned int Fellowship::Pack(void** addr, unsigned int size)` |
| RecalculateEvenXPSplitting | 0x005BA420 | 0x1BA420 | thiscall | `void Fellowship::RecalculateEvenXPSplitting()` |
| RemoveFellow | 0x005BA7C0 | 0x1BA7C0 | thiscall | `int Fellowship::RemoveFellow(unsigned int fellow)` |
| UnPack | 0x005BA630 | 0x1BA630 | thiscall | `int Fellowship::UnPack(void** addr, unsigned int size)` |
| UpdateFellow | 0x005BA870 | 0x1BA870 | thiscall | `int Fellowship::UpdateFellow(unsigned int fellow_id, Fellow* fellow)` |

---

### Fellow

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _name | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | fellow's name |
| 2 | _level | UInt32 | unsigned int | |
| 3 | _cp_cache | UInt32 | unsigned int | cached CP |
| 4 | _lum_cache | UInt32 | unsigned int | cached luminance |
| 5 | _share_loot | int | int | loot sharing flag |
| 6 | _max_health | UInt32 | unsigned int | |
| 7 | _max_stamina | UInt32 | unsigned int | |
| 8 | _max_mana | UInt32 | unsigned int | |
| 9 | _current_health | UInt32 | unsigned int | |
| 10 | _current_stamina | UInt32 | unsigned int | |
| 11 | _current_mana | UInt32 | unsigned int | |

#### Fellow Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor (copy) | 0x005BAA30 | 0x1BAA30 | thiscall | `void Fellow::Fellow(Fellow* rhs)` |
| __Ctor | 0x005BA9E0 | 0x1BA9E0 | thiscall | `void Fellow::Fellow()` |
| operator= | 0x005BAAA0 | 0x1BAAA0 | thiscall | `Fellow& Fellow::operator=(Fellow const&)` |
| GetPackSize | 0x005BAB30 | 0x1BAB30 | thiscall | `unsigned int Fellow::GetPackSize()` |
| Pack | 0x005BAB50 | 0x1BAB50 | thiscall | `unsigned int Fellow::Pack(void** addr, unsigned int size)` |
| UnPack | 0x005BAC10 | 0x1BAC10 | thiscall | `int Fellow::UnPack(void** addr, unsigned int size)` |

---

### gmFellowshipUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | embedded |
| 2 | m_pFellowship | CFellowship* | CFellowship* | |
| 3 | m_iidSelectedFellow | UInt32 | unsigned int | |
| 4 | m_uiAcceptFellowRequestServerContextID | UInt32 | unsigned int | |
| 5 | m_fellowRequestContext | UInt32 | unsigned int | |
| 6 | m_pNotInAFellowshipFrame | UIElement* | UIElement* | |
| 7 | m_pInAFellowshipFrame | UIElement* | UIElement* | |
| 8 | m_pFellowshipNameEntryBox | UIElement_Text* | UIElement_Text* | |
| 9 | m_pCreateFellowshipButton | UIElement_Button* | UIElement_Button* | |
| 10 | m_pFellowshipName | UIElement_Text* | UIElement_Text* | |
| 11 | m_pFellowsListBox | UIElement_ListBox* | UIElement_ListBox* | |
| 12 | m_pFellowLeaderButton | UIElement_Button* | UIElement_Button* | |
| 13 | m_pFellowQuitButton | UIElement_Button* | UIElement_Button* | |
| 14 | m_pFellowOpenButton | UIElement_Button* | UIElement_Button* | |
| 15 | m_pFellowRecruitButton | UIElement_Button* | UIElement_Button* | |
| 16 | m_pFellowDismissButton | UIElement_Button* | UIElement_Button* | |
| 17 | m_pFellowDisbandButton | UIElement_Button* | UIElement_Button* | |

#### gmFellowshipUI Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0048E610 | 0x08E610 | thiscall | `void gmFellowshipUI::gmFellowshipUI(LayoutDesc* _layout, ElementDesc* _full_desc)` |
| AssignLeadershipToFellow | 0x0048F4C0 | 0x08F4C0 | thiscall | `void gmFellowshipUI::AssignLeadershipToFellow(unsigned int i_iidFellow)` |
| Create | 0x0048E6E0 | 0x08E6E0 | cdecl | `UIElement* gmFellowshipUI::Create(LayoutDesc* _layout, ElementDesc* _full_desc)` |
| CreateFellowship | 0x0048FA10 | 0x08FA10 | thiscall | `void gmFellowshipUI::CreateFellowship()` |
| DismissFellow | 0x0048E750 | 0x08E750 | thiscall | `void gmFellowshipUI::DismissFellow(unsigned int i_iidPlayer)` |
| DynamicCast | 0x0048E6B0 | 0x08E6B0 | thiscall | `UIElement* gmFellowshipUI::DynamicCast(unsigned int i_eType)` |
| FellowAdded | 0x0048FF00 | 0x08FF00 | thiscall | `void gmFellowshipUI::FellowAdded(unsigned int i_iidPlayer)` |
| FellowDismissed | 0x0048FC50 | 0x08FC50 | thiscall | `void gmFellowshipUI::FellowDismissed(unsigned int i_iidPlayer)` |
| FellowQuit | 0x0048FDC0 | 0x08FDC0 | thiscall | `void gmFellowshipUI::FellowQuit(unsigned int i_iidPlayer)` |
| FellowUpdated | 0x0048FFB0 | 0x08FFB0 | thiscall | `void gmFellowshipUI::FellowUpdated(unsigned int i_iidPlayer, Fellow* i_fellow, unsigned int i_eUpdateType)` |
| FellowshipDisbanded | 0x0048FB80 | 0x08FB80 | thiscall | `void gmFellowshipUI::FellowshipDisbanded()` |
| GetUIElementType | 0x0048E6D0 | 0x08E6D0 | thiscall | `unsigned int gmFellowshipUI::GetUIElementType()` |
| ListenToElementMessage | 0x004904A0 | 0x0904A0 | thiscall | `UIElementMessageListenResult gmFellowshipUI::ListenToElementMessage(UIElementMessageInfo* i_rMsg)` |
| MakeFellowRequestDialog | 0x00490900 | 0x090900 | thiscall | `bool gmFellowshipUI::MakeFellowRequestDialog(PStringBase<char> i_strRequestor, unsigned int i_uiServerContextID)` |
| OnVisibilityChanged | 0x0048E740 | 0x08E740 | thiscall | `void gmFellowshipUI::OnVisibilityChanged(bool i_bVisible)` |
| PostInit | 0x00490020 | 0x090020 | thiscall | `void gmFellowshipUI::PostInit()` |
| RecruitFellow | 0x0048E810 | 0x08E810 | thiscall | `void gmFellowshipUI::RecruitFellow(unsigned int i_iidPlayer)` |
| RecvNotice_AbortConfirmationRequest | 0x0048E710 | 0x08E710 | thiscall | `void gmFellowshipUI::RecvNotice_AbortConfirmationRequest(int confirmationType, unsigned int context)` |
| RecvNotice_CloseDialog | 0x0048F5A0 | 0x08F5A0 | thiscall | `void gmFellowshipUI::RecvNotice_CloseDialog(unsigned int context, PropertyCollection* data)` |
| RecvNotice_FellowAdded | 0x004908E0 | 0x0908E0 | thiscall | `void gmFellowshipUI::RecvNotice_FellowAdded(unsigned int i_iidPlayer)` |
| RecvNotice_FellowDismissed | 0x004908D0 | 0x0908D0 | thiscall | `void gmFellowshipUI::RecvNotice_FellowDismissed(unsigned int i_iidPlayer)` |
| RecvNotice_FellowQuit | 0x004908C0 | 0x0908C0 | thiscall | `void gmFellowshipUI::RecvNotice_FellowQuit(unsigned int i_iidPlayer)` |
| RecvNotice_FellowUpdated | 0x004908F0 | 0x0908F0 | thiscall | `void gmFellowshipUI::RecvNotice_FellowUpdated(unsigned int i_iidPlayer, Fellow* i_fellow, unsigned int i_uiUpdateType)` |
| RecvNotice_FellowshipDisbanded | 0x004908B0 | 0x0908B0 | thiscall | `void gmFellowshipUI::RecvNotice_FellowshipDisbanded()` |
| RecvNotice_FellowshipRequest | 0x00490B60 | 0x090B60 | thiscall | `void gmFellowshipUI::RecvNotice_FellowshipRequest(AC1Legacy::PStringBase<char>* i_strRequestor, unsigned int i_uiContextID)` |
| RecvNotice_FellowshipUpdate | 0x00490770 | 0x090770 | thiscall | `void gmFellowshipUI::RecvNotice_FellowshipUpdate(CFellowship* i_fellowship)` |
| RecvNotice_SelectionChanged | 0x0048F4A0 | 0x08F4A0 | thiscall | `void gmFellowshipUI::RecvNotice_SelectionChanged()` |
| Register | 0x0048E980 | 0x08E980 | cdecl | `void gmFellowshipUI::Register()` |
| Update | 0x0048F720 | 0x08F720 | thiscall | `void gmFellowshipUI::Update()` |
| UpdateButtons | 0x0048E9A0 | 0x08E9A0 | thiscall | `void gmFellowshipUI::UpdateButtons()` |
| UpdateFellowSelection | 0x0048F3D0 | 0x08F3D0 | thiscall | `void gmFellowshipUI::UpdateFellowSelection()` |
| UpdateFellowStats | 0x0048EE00 | 0x08EE00 | thiscall | `void gmFellowshipUI::UpdateFellowStats(unsigned int i_iidPlayer)` |
| UpdateFellowVitals | 0x0048F040 | 0x08F040 | thiscall | `void gmFellowshipUI::UpdateFellowVitals(unsigned int i_iidPlayer)` |

---

### FellowshipSystem

No struct fields (static utility class).

#### FellowshipSystem Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| GetEvenSplitXPPctg | 0x005BACE0 | 0x1BACE0 | cdecl | `float FellowshipSystem::GetEvenSplitXPPctg(unsigned int uiNumFellows)` |
| GetExperienceProportion | 0x005BACC0 | 0x1BACC0 | cdecl | `unsigned int FellowshipSystem::GetExperienceProportion(unsigned int level)` |

---

## Allegiance Structs

### AllegianceRankData

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _id | UInt32 | unsigned int | |
| 2 | _rank | UInt32 | unsigned int | |

No functions defined.

---

### AllegianceData

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _id | UInt32 | unsigned int | member IID |
| 2 | _name | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | |
| 3 | _gender | UInt32 | unsigned int | |
| 4 | _hg | UInt32 | unsigned int | heritage group |
| 5 | _rank | UInt32 | unsigned int | allegiance rank |
| 6 | _level | UInt32 | unsigned int | character level |
| 7 | _bitfield | UInt32 | unsigned int | misc flags |
| 8 | _cp_tithed | UInt32 | unsigned int | CP tithed to patron |
| 9 | _cp_cached | UInt32 | unsigned int | cached CP |
| 10 | _loyalty | UInt32 | unsigned int | loyalty skill |
| 11 | _leadership | UInt32 | unsigned int | leadership skill |
| 12 | _time_online | int | int | time online (seconds?) |
| 13 | _allegiance_age | int | int | time in allegiance |

#### AllegianceData Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor (copy) | 0x005B78E0 | 0x1B78E0 | thiscall | `void AllegianceData::AllegianceData(AllegianceData* rhs)` |
| __Ctor | 0x005B7670 | 0x1B7670 | thiscall | `void AllegianceData::AllegianceData()` |
| operator= | 0x005B7740 | 0x1B7740 | thiscall | `AllegianceData& AllegianceData::operator=(AllegianceData const&)` |
| GetFullName | 0x005B7A40 | 0x1B7A40 | thiscall | `int AllegianceData::GetFullName(AC1Legacy::PStringBase<char>* name)` |
| GetPackSize | 0x005B77E0 | 0x1B77E0 | thiscall | `unsigned int AllegianceData::GetPackSize()` |
| GetTitle | 0x005B7620 | 0x1B7620 | thiscall | `int AllegianceData::GetTitle(AC1Legacy::PStringBase<char>* title)` |
| IsLoggedIn | 0x005B7640 | 0x1B7640 | thiscall | `int AllegianceData::IsLoggedIn()` |
| Pack | 0x005B7800 | 0x1B7800 | thiscall | `unsigned int AllegianceData::Pack(void** addr, unsigned int size)` |
| SetMayPassupExperience | 0x005B7650 | 0x1B7650 | thiscall | `void AllegianceData::SetMayPassupExperience(int bMayPassupExperience)` |
| UnPack | 0x005B7940 | 0x1B7940 | thiscall | `int AllegianceData::UnPack(void** addr, unsigned int size)` |

---

### AllegianceNode

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _patron | AllegianceNode* | AllegianceNode* | pointer up the tree |
| 2 | _peer | AllegianceNode* | AllegianceNode* | sibling vassal |
| 3 | _vassal | AllegianceNode* | AllegianceNode* | first child vassal |
| 4 | _data | AllegianceData | AllegianceData | inline member data |

#### AllegianceNode Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x005BA150 | 0x1BA150 | thiscall | `void AllegianceNode::AllegianceNode(AllegianceData* data)` |
| Pack | 0x005BA130 | 0x1BA130 | thiscall | `unsigned int AllegianceNode::Pack(void** addr, unsigned int size)` |
| UnPack | 0x005BA140 | 0x1BA140 | thiscall | `int AllegianceNode::UnPack(void** addr, unsigned int size)` |

---

### AllegianceHierarchy

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | m_oldVersion | AllegianceVersion | AllegianceVersion | embedded version |
| 2 | m_pMonarch | AllegianceNode* | AllegianceNode* | root of hierarchy tree |
| 3 | m_total | UInt32 | unsigned int | total member count |
| 4 | m_monarchBroadcastTime | int | int | |
| 5 | m_spokesBroadcastTime | int | int | |
| 6 | m_monarchBroadcastsToday | UInt32 | unsigned int | |
| 7 | m_spokesBroadcastsToday | UInt32 | unsigned int | |
| 8 | m_motd | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | message of the day |
| 9 | m_motdSetBy | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | |
| 10 | m_AllegianceName | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | |
| 11 | m_NameLastSetTime | int | int | |
| 12 | m_chatRoomID | UInt32 | unsigned int | allegiance chat room |
| 13 | m_AllegianceOfficers | PHashTable\<UInt32,UInt32\> | PHashTable\<unsigned int,unsigned int\> | |
| 14 | m_OfficerTitles | PSmartArray\<AC1Legacy.PStringBase\<char\>\> | PSmartArray\<PStringBase\<char\>\> | |
| 15 | m_BindPoint | Position | Position | allegiance bind point |
| 16 | m_isLocked | int | int | |
| 17 | m_ApprovedVassal | UInt32 | unsigned int | |

#### AllegianceHierarchy Functions

Note: `__Ctor` is DEADBEEF (unverified); candidate .text: 0x005B77F0.

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| operator= | 0x005B8AD0 | 0x1B8AD0 | thiscall | `int AllegianceHierarchy::operator=(int)` |
| Add | 0x005B7FD0 | 0x1B7FD0 | thiscall | `int AllegianceHierarchy::Add(const unsigned int patron, AllegianceData* new_data)` |
| Clear | 0x005B8550 | 0x1B8550 | thiscall | `void AllegianceHierarchy::Clear()` |
| GetFirstVassal | 0x005B7F00 | 0x1B7F00 | thiscall | `unsigned int AllegianceHierarchy::GetFirstVassal(unsigned int id, AllegianceData* retval)` |
| GetMonarchID | 0x005B7E10 | 0x1B7E10 | thiscall | `unsigned int AllegianceHierarchy::GetMonarchID()` |
| GetNextVassal | 0x005B7F40 | 0x1B7F40 | thiscall | `unsigned int AllegianceHierarchy::GetNextVassal(unsigned int vassal_id, AllegianceData* retval)` |
| GetPackSize | 0x005B8100 | 0x1B8100 | thiscall | `unsigned int AllegianceHierarchy::GetPackSize()` |
| GetPatron | 0x005B7EC0 | 0x1B7EC0 | thiscall | `unsigned int AllegianceHierarchy::GetPatron(const unsigned int id, AllegianceData* retval)` |
| LookUp | 0x005B7E90 | 0x1B7E90 | thiscall | `int AllegianceHierarchy::LookUp(const unsigned int id, AllegianceData* retval)` |
| Pack | 0x005B81A0 | 0x1B81A0 | thiscall | `unsigned int AllegianceHierarchy::Pack(void** addr, unsigned int size)` |
| PackNode | 0x005B7E20 | 0x1B7E20 | thiscall | `unsigned int AllegianceHierarchy::PackNode(AllegianceNode* node, void** addr, unsigned int size)` |
| Search | 0x005B7DD0 | 0x1B7DD0 | thiscall | `AllegianceNode* AllegianceHierarchy::Search(const unsigned int id, AllegianceNode* node)` |
| UnPack | 0x005B8660 | 0x1B8660 | thiscall | `int AllegianceHierarchy::UnPack(void** addr, unsigned int size)` |

---

### AllegianceProfile

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _allegiance | AllegianceHierarchy | AllegianceHierarchy | full hierarchy (inline) |
| 2 | _total_members | UInt32 | unsigned int | |
| 3 | _total_vassals | UInt32 | unsigned int | direct vassals of player |

Note: `__Ctor`, `GetPackSize`, and `Pack` are all DEADBEEF (unverified).

#### AllegianceProfile Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| operator= | 0x005B7B10 | 0x1B7B10 | thiscall | `AllegianceProfile& AllegianceProfile::operator=(AllegianceProfile const&)` |
| Clear | 0x005B7B50 | 0x1B7B50 | thiscall | `void AllegianceProfile::Clear()` |
| GetData | 0x005B7BD0 | 0x1B7BD0 | thiscall | `int AllegianceProfile::GetData(unsigned int id, AllegianceData* retval)` |
| GetFirstVassal | 0x005B7BB0 | 0x1B7BB0 | thiscall | `unsigned int AllegianceProfile::GetFirstVassal(unsigned int id, AllegianceData* retval)` |
| GetMonarch | 0x005B7B70 | 0x1B7B70 | thiscall | `unsigned int AllegianceProfile::GetMonarch(AllegianceData* retval)` |
| GetNextVassal | 0x005B7BC0 | 0x1B7BC0 | thiscall | `unsigned int AllegianceProfile::GetNextVassal(unsigned int vassal_id, AllegianceData* retval)` |
| GetPatron | 0x005B7BA0 | 0x1B7BA0 | thiscall | `unsigned int AllegianceProfile::GetPatron(unsigned int id, AllegianceData* retval)` |
| UnPack | 0x005B7C80 | 0x1B7C80 | thiscall | `int AllegianceProfile::UnPack(void** addr, unsigned int size)` |

---

### AllegianceAppraisalProfile

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | m_AllegianceName | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | |
| 2 | _mtitle | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | monarch title |
| 3 | _ptitle | AC1Legacy.PStringBase\<char\> | PStringBase\<char\> | patron title |
| 4 | _followers | int | int | follower count |

No functions defined.

---

### CAllegianceProfile

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | AllegianceProfile | AllegianceProfile | base (expands inline) |

#### CAllegianceProfile Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0059A080 | 0x19A080 | thiscall | `void CAllegianceProfile::CAllegianceProfile()` |

---

### CAllegianceHierarchy

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | AllegianceHierarchy | AllegianceHierarchy | base (expands inline) |

No functions defined (inherits AllegianceHierarchy).

---

### CAllegianceData

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | AllegianceData | AllegianceData | base (expands inline) |

#### CAllegianceData Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0059A040 | 0x19A040 | thiscall | `void CAllegianceData::CAllegianceData()` |

---

### CAllegianceNode

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | AllegianceNode | AllegianceNode | base (expands inline) |

No functions defined.

---

### ClientAllegianceSystem

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | ClientSystem | ClientSystem | base |
| 1 | m_cTurbineRefCount | Turbine_RefCount | Turbine_RefCount | embedded |
| 2 | m_allegianceProfile | CAllegianceProfile | CAllegianceProfile | inline (full hierarchy) |

#### ClientAllegianceSystem Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x0056AEF0 | 0x16AEF0 | thiscall | `void ClientAllegianceSystem::ClientAllegianceSystem()` |
| GetAllegianceSystem | 0x0056AD30 | 0x16AD30 | cdecl | `ClientAllegianceSystem* ClientAllegianceSystem::GetAllegianceSystem()` |
| Handle_Allegiance__AllegianceInfoResponseEvent | 0x0056AF70 | 0x16AF70 | thiscall | `unsigned int ClientAllegianceSystem::Handle_Allegiance__AllegianceInfoResponseEvent(unsigned int target, CAllegianceProfile* prof)` |
| Handle_Allegiance__AllegianceLoginNotificationEvent | 0x0056AD90 | 0x16AD90 | thiscall | `unsigned int ClientAllegianceSystem::Handle_Allegiance__AllegianceLoginNotificationEvent(unsigned int member, int bNowLoggedIn)` |
| Handle_Allegiance__AllegianceUpdate | 0x0056AEC0 | 0x16AEC0 | thiscall | `unsigned int ClientAllegianceSystem::Handle_Allegiance__AllegianceUpdate(CAllegianceProfile* prof, unsigned int rank)` |
| Handle_Allegiance__AllegianceUpdateAborted | 0x0056AD70 | 0x16AD70 | thiscall | `unsigned int ClientAllegianceSystem::Handle_Allegiance__AllegianceUpdateAborted(const unsigned int etype)` |
| OnEndCharacterSession | 0x0056AD40 | 0x16AD40 | thiscall | `void ClientAllegianceSystem::OnEndCharacterSession()` |
| OnShutdown | 0x0056AD50 | 0x16AD50 | thiscall | `void ClientAllegianceSystem::OnShutdown()` |
| QueryInterface | 0x0056ADF0 | 0x16ADF0 | thiscall | `TResult* ClientAllegianceSystem::QueryInterface(TResult* result, Turbine_GUID* i_rcInterface, void** o_ppvInterface)` |
| Release | 0x0056AF40 | 0x16AF40 | thiscall | `unsigned int ClientAllegianceSystem::Release()` |

#### ClientAllegianceSystem Globals

| name | VA | RVA | type |
|------|----|-----|------|
| s_pAllegianceSystem | 0x008715BC | 0x4715BC | ClientAllegianceSystem* |

Note: The C# binding dereferences the pointer at declaration: `*(ClientAllegianceSystem**)0x008715BC`, so 0x008715BC holds a pointer to the singleton.

---

### gmAllegianceUI

Accessed via: `(gmAllegianceUI*)GlobalEventHandler.geh->ResolveHandler(5100037)`

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | embedded |
| 2 | a2 | QualityChangeHandler | QualityChangeHandler | embedded |
| 3 | m_bAwaitingUpdate | Byte | bool | |
| 4 | m_iidSelectedVassal | UInt32 | unsigned int | |
| 5 | m_iidPossibleNewPatron | UInt32 | unsigned int | |
| 6 | m_iidPossibleKickedVassal | UInt32 | unsigned int | |
| 7 | m_uiAcceptSwearServerContextID | UInt32 | unsigned int | |
| 8 | m_pAllegianceName | UIElement_Text* | UIElement_Text* | |
| 9 | m_pPlayerFollowers | UIElement_Text* | UIElement_Text* | |
| 10 | m_pPlayerRank | UIElement_Text* | UIElement_Text* | |
| 11 | m_pMonarchField | UIElement* | UIElement* | |
| 12 | m_pMonarchLabel | UIElement_Text* | UIElement_Text* | |
| 13 | m_pMonarchName | UIElement_Text* | UIElement_Text* | |
| 14 | m_pMonarchFollowers | UIElement_Text* | UIElement_Text* | |
| 15 | m_pPatronField | UIElement* | UIElement* | |
| 16 | m_pPatronName | UIElement_Text* | UIElement_Text* | |
| 17 | m_pVassalListBox | UIElement_ListBox* | UIElement_ListBox* | |
| 18 | m_pSwearButton | UIElement_Button* | UIElement_Button* | |
| 19 | m_pBreakButton | UIElement_Button* | UIElement_Button* | |
| 20 | m_pKickButton | UIElement_Button* | UIElement_Button* | |
| 21 | m_swearContext | UInt32 | unsigned int | |
| 22 | m_acceptSwearContext | UInt32 | unsigned int | |
| 23 | m_breakContext | UInt32 | unsigned int | |
| 24 | m_kickContext | UInt32 | unsigned int | |

#### gmAllegianceUI Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| __Ctor | 0x00490E20 | 0x090E20 | thiscall | `void gmAllegianceUI::gmAllegianceUI(LayoutDesc* _layout, ElementDesc* _full_desc)` |
| CloseAcceptSwearConfirmationDialog | 0x00490D30 | 0x090D30 | thiscall | `bool gmAllegianceUI::CloseAcceptSwearConfirmationDialog(bool i_bConfirm)` |
| CloseBreakConfirmationDialog | 0x00490D70 | 0x090D70 | thiscall | `bool gmAllegianceUI::CloseBreakConfirmationDialog(bool i_bConfirm)` |
| CloseKickConfirmationDialog | 0x00490DE0 | 0x090DE0 | thiscall | `bool gmAllegianceUI::CloseKickConfirmationDialog(bool i_bConfirm)` |
| Create | 0x00490FF0 | 0x090FF0 | cdecl | `UIElement* gmAllegianceUI::Create(LayoutDesc* _layout, ElementDesc* _full_desc)` |
| DynamicCast | 0x00490EF0 | 0x090EF0 | thiscall | `UIElement* gmAllegianceUI::DynamicCast(unsigned int i_eType)` |
| GetUIElementType | 0x00490F10 | 0x090F10 | thiscall | `unsigned int gmAllegianceUI::GetUIElementType()` |
| ListenToElementMessage | 0x00493310 | 0x093310 | thiscall | `UIElementMessageListenResult gmAllegianceUI::ListenToElementMessage(UIElementMessageInfo* i_rMsg)` |
| ListenToGlobalMessage | 0x00490B90 | 0x090B90 | thiscall | `void gmAllegianceUI::ListenToGlobalMessage(unsigned int i_messageID, int i_data_int)` |
| MakeAcceptSwearConfirmationDialog | 0x00492C70 | 0x092C70 | thiscall | `bool gmAllegianceUI::MakeAcceptSwearConfirmationDialog(PStringBase<char> i_strRequestor, unsigned int i_uiServerContextID)` |
| MakeBreakConfirmationDialog | 0x00492ED0 | 0x092ED0 | thiscall | `bool gmAllegianceUI::MakeBreakConfirmationDialog()` |
| MakeKickConfirmationDialog | 0x004930F0 | 0x0930F0 | thiscall | `bool gmAllegianceUI::MakeKickConfirmationDialog()` |
| MakeSwearConfirmationDialog | 0x00492A90 | 0x092A90 | thiscall | `bool gmAllegianceUI::MakeSwearConfirmationDialog()` |
| OnQualityRemoved | 0x00491090 | 0x091090 | thiscall | `void gmAllegianceUI::OnQualityRemoved(CWeenieObject* cwobj, StatType stype, unsigned int senum)` |
| OnVisibilityChanged | 0x00491520 | 0x091520 | thiscall | `void gmAllegianceUI::OnVisibilityChanged(bool i_bVisible)` |
| PostInit | 0x00491170 | 0x091170 | thiscall | `void gmAllegianceUI::PostInit()` |
| RecvNotice_AbortConfirmationRequest | 0x00491060 | 0x091060 | thiscall | `void gmAllegianceUI::RecvNotice_AbortConfirmationRequest(int confirmationType, unsigned int context)` |
| RecvNotice_AllegianceLogin | 0x00492500 | 0x092500 | thiscall | `void gmAllegianceUI::RecvNotice_AllegianceLogin(unsigned int i_iidMember, bool i_bNowLoggedIn)` |
| RecvNotice_AllegianceUpdate | 0x00492A60 | 0x092A60 | thiscall | `void gmAllegianceUI::RecvNotice_AllegianceUpdate(CAllegianceProfile* i_prof, unsigned int i_uiRank)` |
| RecvNotice_AllegianceUpdateAborted | 0x00492A70 | 0x092A70 | thiscall | `void gmAllegianceUI::RecvNotice_AllegianceUpdateAborted(unsigned int i_etype)` |
| RecvNotice_CloseDialog | 0x00492340 | 0x092340 | thiscall | `void gmAllegianceUI::RecvNotice_CloseDialog(unsigned int context, PropertyCollection* data)` |
| RecvNotice_EnchantmentsChanged | 0x00492330 | 0x092330 | thiscall | `void gmAllegianceUI::RecvNotice_EnchantmentsChanged()` |
| RecvNotice_PlayerDescReceived | 0x00491020 | 0x091020 | thiscall | `void gmAllegianceUI::RecvNotice_PlayerDescReceived(CACQualities* i_playerDesc, CPlayerModule* i_playerModule)` |
| RecvNotice_SelectionChanged | 0x00491050 | 0x091050 | thiscall | `void gmAllegianceUI::RecvNotice_SelectionChanged()` |
| RecvNotice_SwearAllegianceRequest | 0x004933F0 | 0x0933F0 | thiscall | `void gmAllegianceUI::RecvNotice_SwearAllegianceRequest(AC1Legacy::PStringBase<char>* i_strRequestor, unsigned int i_uiContext)` |
| Register | 0x004914D0 | 0x0914D0 | cdecl | `void gmAllegianceUI::Register()` |
| Update | 0x00492950 | 0x092950 | thiscall | `void gmAllegianceUI::Update()` |
| UpdateBreakButton | 0x00490CB0 | 0x090CB0 | thiscall | `void gmAllegianceUI::UpdateBreakButton()` |
| UpdateMonarchData | 0x00491E20 | 0x091E20 | thiscall | `void gmAllegianceUI::UpdateMonarchData()` |
| UpdatePatronData | 0x00491AA0 | 0x091AA0 | thiscall | `void gmAllegianceUI::UpdatePatronData()` |
| UpdatePlayerData | 0x00491610 | 0x091610 | thiscall | `void gmAllegianceUI::UpdatePlayerData()` |
| UpdateSwearButton | 0x00490BC0 | 0x090BC0 | thiscall | `void gmAllegianceUI::UpdateSwearButton()` |
| UpdateVassalsData | 0x00492620 | 0x092620 | thiscall | `void gmAllegianceUI::UpdateVassalsData()` |

---

### AllegianceSystem

No struct fields (static utility class). All Get*Title functions are DEADBEEF (unverified); candidate .text addresses exist in comments but omitted here since none are verified. Only `GetTitle` is verified.

#### AllegianceSystem Functions

| function | VA | RVA | conv | C++ signature |
|----------|-----|-----|------|---------------|
| GetTitle | 0x005B9F10 | 0x1B9F10 | cdecl | `int AllegianceSystem::GetTitle(unsigned int rank, unsigned int hg, unsigned int g, AC1Legacy::PStringBase<char>* title)` |

All per-race/gender title functions (GetAluvianMaleTitle, GetAluvianFemaleTitle, GetGharundimMaleTitle, etc.) are DEADBEEF (unverified).

---

## Chat Struct

### ChatInterface

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | gmNoticeHandler | gmNoticeHandler | base |
| 1 | a1 | UIElement_Field | UIElement_Field | embedded |
| 2 | m_eWindowID | uint | unsigned int | which chat window |
| 3 | m_fDefaultOpacity | float | float | |
| 4 | m_fActiveOpacity | float | float | |
| 5 | m_fCurrentOpacity | float | float | |
| 6 | m_chatEntry | UIElement_Text* | UIElement_Text* | text input box |
| 7 | m_chatLog | UIElement_Text* | UIElement_Text* | scrolling log |
| 8 | m_chatNewNonVisibleTextIndicator | UIElement* | UIElement* | new-text notification widget |
| 9 | m_llTextTypeFilter | ulong | unsigned __int64 | 64-bit channel filter mask |
| 10 | m_pChatTargetButtonText | UIElement_Text* | UIElement_Text* | |

Note: `m_InputHistory` (PStringBaseArray\<ushort\>), `m_LastInputHistoryPos` (uint), and `m_pCCS` (ClientCommunicationSystem*) are commented out in the source -- present in the struct but bindings not exposed. `m_llTextTypeFilter` is 8 bytes (ulong/uint64) -- offsets after field 9 cannot be computed without knowing sizes of embedded gmNoticeHandler and UIElement_Field.

No functions defined in ChatInterface.cs.

---

## Notes / Gotchas

- `ClientFellowshipSystem::s_pFellowshipSystem` at VA 0x0087150C is a pointer-to-pointer (ClientFellowshipSystem**); dereference once to get the singleton.
- `ClientAllegianceSystem::s_pAllegianceSystem` at VA 0x008715BC is also a double-pointer. The C# source explicitly shows `*(ClientAllegianceSystem**)0x008715BC`.
- `AllegianceNode` uses a singly-linked list style for the tree: `_patron` (up), `_peer` (next sibling), `_vassal` (first child). Walk vassals via `_peer` chain.
- `ChatInterface::m_llTextTypeFilter` is a `ulong` (8 bytes) -- this breaks naive 4-byte stride offset calculation for fields after it. Do not attempt to compute offsets for the commented-out trailing fields without knowing the full sizes of gmNoticeHandler and UIElement_Field.
- `gmAllegianceUI` is accessed at runtime via `GlobalEventHandler.geh->ResolveHandler(5100037)` -- not a static global.
- `AllegianceSystem::GetTitle` dispatches to per-race/gender helpers (all DEADBEEF); the dispatcher itself (VA 0x005B9F10) is the only verified entry point for title lookup.
- `Handle_Fellowship__Disband` has two conflicting .text comment addresses (0x00569E70, 0x0056AC10) and is DEADBEEF -- treat as unverified until confirmed against the live binary.

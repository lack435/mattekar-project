# Network Layer RE Reference

Scope: Network layer -- NetBlob, packet/message dispatch, connection objects, and chat/communication messaging.

Source: `Chorizite.NativeClientBootstrapper/AcClient/Net.cs`, `Chorizite.NativeClientBootstrapper/AcClient/Communication.cs`

---

## Globals

| name | VA | RVA | type |
|---|---|---|---|
| `SharedNet::s_pNet` | 0x00846F18 | 0x446F18 | `SharedNet**` |
| `QualityRegistrar::s_pQR` | 0x008F958C | 0x4F958C | `QualityRegistrar**` |
| `FlowQueue::m_pBlobsDequeuedCounter` | 0x00846F64 | 0x446F64 | `PerfMonCounter<UInt64>**` |

---

## Enums

### `PacketInfo::Protocol`
```
fe_tcp = 0x0
be_tcp = 0x1
fe_udp = 0x2
```

### `sockaddr_in::Sin_family`
```
AF_UNSPEC    = 0
AF_UNIX      = 1
AF_INET      = 2   // used by AC
AF_IMPLINK   = 3
AF_PUP       = 4
AF_CHAOS     = 5
AF_NS        = 6
AF_IPX       = 6
AF_ISO       = 7
AF_OSI       = 7
AF_ECMA      = 8
AF_DATAKIT   = 9
AF_CCITT     = 10
AF_SNA       = 11
AF_DECnet    = 12
AF_DLI       = 13
AF_LAT       = 14
AF_HYLINK    = 15
AF_APPLETALK = 16
AF_NETBIOS   = 17
AF_VOICEVIEW = 18
AF_FIREFOX   = 19
AF_UNKNOWN1  = 20
AF_BAN       = 21
AF_ATM       = 22
AF_INET6     = 23
AF_CLUSTER   = 24
AF_12844     = 25
AF_IRDA      = 26
AF_NETDES    = 28
AF_MAX       = 29
```

### `TimeSource_QueryPerformanceCounter::StateFlags`
```
sfInitialized = 0x0
sfDisableQPC  = 0x1
```

### `ClientNet::WAIT_RESULT`
```
UNDEF_WAIT_RESULT           = 0x0
DONE_WAIT_RESULT            = 0x1
FAILED_WAIT_RESULT          = 0x2
ROUTED_WAIT_RESULT          = 0x3
NO_LOGON_SERVER_WAIT_RESULT = 0x4
EXPIRED_ZONE_TICKET_RESULT  = 0x5
FORCE_WAIT_RESULT_32_BIT    = 0x7FFFFFFF
```

---

## Structs

### `NetAuthenticator`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | StreamPackObj | StreamPackObj | embedded base |
| 1 | m_dwAuthType | UInt32 | |
| 2 | m_dwAuthFlags | UInt32 | |
| 3 | m_dwConnectionSequenceNumber | UInt32 | |
| 4 | m_Account | accountID | |
| 5 | m_AccountToLogonAs | accountID | |
| 6 | m_CryptoData | CGrowBuffer | |
| 7 | m_ExtraData | CGrowBuffer | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### `NetAuthenticator::CGrowBuffer`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | m_pBuf | Char* | |
| 1 | m_cbAllocatedSize | UInt32 | |
| 2 | m_cbCurSize | UInt32 | |

### `NetError`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | PackObj | PackObj | embedded base |
| 1 | m_stringID | UInt32 | |
| 2 | m_tableID | Int32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `Sockaddr`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | sa_family | UInt16 | |
| 1 | sa_data[14] | fixed Char[14] | |

### `sockaddr_in`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | sin_family | Sin_family (Int16) | AF_INET = 2 |
| 1 | sin_port | UInt16 | network byte order |
| 2 | sin_addr | in_addr | |
| 3 | sin_zero[8] | fixed Char[8] | padding |

### `in_addr` (explicit layout, union)

All fields at offset 0 (union):
- `S_addr` UInt32 -- full IPv4 address
- `s_w1` / `s_w2` UInt16 -- word halves
- `s_b1..s_b4` Char -- individual octets

### `PacketInfo`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | cbPacketInfo | UInt32 | |
| 1 | saRemote | Sockaddr* | |
| 2 | cbData | UInt32 | |
| 3 | pvData | void* | |
| 4 | aIOVecs | _WSABUF* | |
| 5 | nVecs | UInt32 | |
| 6 | cbRemote | UInt32 | |
| 7 | eProto | Protocol (UInt32) | |
| 8 | iovOldSchool | _WSABUF | embedded |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `_WSABUF`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | len | UInt32 | |
| 1 | buf | Char* | |

### `LoggingFunctions`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | pfnRecvLogger | cdecl fn ptr | `(PacketInfo*, UInt32) -> void` |
| 1 | pfnSendLogger | cdecl fn ptr | `(PacketInfo*, UInt32) -> void` |
| 2 | pfnUncompressedRecvLogger | cdecl fn ptr | `(PacketInfo*, UInt32) -> void` |
| 3 | pfnUncompressedSendLogger | cdecl fn ptr | `(PacketInfo*, UInt32) -> void` |
| 4 | dwUserLoggingData | UInt32 | |

### `ProtoHeader`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | seqID_ | UInt32 | |
| 1 | header_ | UInt32 | flags/mask |
| 2 | checksum_ | UInt32 | |
| 3 | recID_ | UInt16 | |
| 4 | interval_ | UInt16 | (Int32erval_ in source) |
| 5 | datalen_ | UInt16 | |
| 6 | iteration_ | UInt16 | |

### `COptionalHeader`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | _ref | Turbine_RefCount | |
| 1 | m_dwMask | UInt32 | identifies header type |
| 2 | m_Flags | UInt32 | |
| 3 | m_pData | Char* | |
| 4 | m_cbData | UInt32 | |

### `CConnectData`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | ServerTime | Double | 8-byte |
| 1 | qwCookie | UInt64 | 8-byte |
| 2 | NetID | UInt32 | |
| 3 | OutgoingSeed | UInt32 | crypto |
| 4 | IncomingSeed | UInt32 | crypto |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CConnectHeader`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | COptionalHeader | COptionalHeader | embedded |
| 1 | m_Data | CConnectData | embedded |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CReferralStruct`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | qwCookie | UInt64 | |
| 1 | Addr | sockaddr_in | |
| 2 | idServer | UInt16 | |
| 3 | padding | UInt16 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CServerSwitchStruct`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | dwSeqNo | CTimestamp\<UInt32\> | |
| 1 | Type | ServerSwitchType | |

### `CTimeSyncHeader`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | COptionalHeader | COptionalHeader | embedded base |
| 1 | m_time | Double | server timestamp |

### `BlobFragHeader_t`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | blobID | UInt64 | |
| 1 | numFrags | UInt16 | |
| 2 | blobFragSize | UInt16 | |
| 3 | blobNum | UInt16 | |
| 4 | queueID | UInt16 | |

### `BlobFrag`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | _ref | Turbine_RefCount | |
| 1 | blobNextFrag_ | BlobFrag* | singly-linked list |
| 2 | hdrWrite_ | BlobFragHeader_t* | |
| 3 | hdrRead_ | BlobFragHeader_t* | |
| 4 | memberHeader_ | BlobFragHeader_t | embedded |
| 5 | dat_ | Char* | payload data |
| 6 | myBlob_ | NetBlob* | owning blob |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `NetPacket`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | _ref | Turbine_RefCount | |
| 1 | next_ | NetPacket* | singly-linked |
| 2 | specialFragList_ | COptionalHeader** | array[32] |
| 3 | numSpecialFrags_ | UInt32 | |
| 4 | fragList_ | BlobFrag** | array[29] |
| 5 | numFrags_ | UInt32 | |
| 6 | recipient_ | UInt16 | |
| 7 | realPriority_ | UInt32 | |
| 8 | size_ | UInt32 | |
| 9 | seqNum_ | UInt32 | |
| 10 | cryptoKey_ | UInt32 | |
| 11 | checksum_ | UInt32 | |
| 12 | flags_ | UInt32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CNetLayerPacket`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | NetPacket | NetPacket | embedded |
| 1 | m_Hdr | ProtoHeader | embedded |
| 2 | m_Data[65484] | fixed Char[65484] | packet buffer |
| 3 | m_Addr | sockaddr_in | remote address |
| 4 | m_Iter | CBufferIterator | parse cursor |
| 5 | m_bValid | Byte | |
| 6 | m_pRecv | ReceiverData* | |
| 7 | m_pRecip | RecipientData* | |
| 8 | m_CryptoKey | UInt32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CBufferIterator`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | m_pBuf | Char* | |
| 1 | m_dwCurOfs | UInt32 | |
| 2 | m_cbBufSize | UInt32 | |

### `ReceiverData`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | m_RecID | UInt16 | |
| 1 | iteration_ | UInt16 | |
| 2 | highestIDReceived_ | UInt32 | |
| 3 | next_ | ReceiverData* | |
| 4 | prev_ | ReceiverData* | |
| 5 | timeStamp_ | Double | |
| 6 | m_LocalTimeLastGotData | Double | |
| 7 | cryptoOutgoing_ | CryptoSystem* | |
| 8 | cryptoIncoming_ | CryptoSystem* | |
| 9 | keyExch_ | NetKeyExch* | |
| 10 | m_NetID | UInt16 | |
| 11 | m_Addr | sockaddr_in | embedded |
| 12 | m_CurrentRemoteInterval | UInt16 | |
| 13 | m_NakState | ReceiverState | |
| 14 | m_ConnectionState | ConnectionState | |
| 15 | m_SeqIDsWeNAKed | AVL\<UInt32,UInt32\> | |
| 16 | m_TimeLastConnectionStateChanged | Double | |
| 17 | lastSentHandshake_ | Double | |
| 18 | m_BytesReceived | UInt32 | |
| 19 | m_qwReferralCookie | UInt64 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `RecipientData`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | lastTouched_ | Double | |
| 1 | timeAllocated_ | Double | |
| 2 | m_ConnectionState | ConnectionState | |
| 3 | waitingBlobs_ | NIList\<NetBlob\> | |
| 4 | flowQueue_ | ClientFlowQueue | embedded |
| 5 | next_ | RecipientData* | |
| 6 | recID_ | UInt16 | |
| 7 | onQueue_ | Int32 | |
| 8 | dependencies_ | Indicator* | |
| 9 | gidPlayer_ | UInt32 | player GID |
| 10 | flushNum_ | UInt32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `SharedNet`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | Vtbl* | |
| 1 | _gap | fixed Byte[4] | alignment pad |
| 2 | m_sockRead | UInt32 | socket handle |
| 3 | m_sockWrite | UInt32 | socket handle |
| 4 | dh_ | PortalDH* | Diffie-Hellman |
| 5 | netID_ | UInt16 | |
| 6 | receivers_[34816] | fixed Byte[34816] | in-place receiver table |
| 7 | connectionsHead_ | ReceiverData* | |
| 8 | connectionsTail_ | ReceiverData* | |
| 9 | lastDidUseTime_ | Double | |
| 10 | m_UseTime_TimeLimit | CQuickTimer | |
| 11 | m_packetStatsIncoming | PacketStatsIncoming | |
| 12 | m_pBytesSentCounter | PerfMonCounter\<UInt64\>* | |
| 13 | m_pBytesReceivedCounter | PerfMonCounter\<UInt64\>* | |
| 14 | m_pBadPacketsReceivedCounter | PerfMonCounter\<UInt64\>* | |
| 15 | m_pBadPacketsReceivedRawCounter | PerfMonCounter\<UInt64\>* | |
| 16 | m_pPacketsRetransmittedCounter | PerfMonCounter\<UInt64\>* | |
| 17 | m_Loggers | LoggingFunctions | embedded |
| 18 | m_pIncomingPacket | CNetLayerPacket* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### `SharedNet::Vtbl` (function pointer slots in order)

| slot | name | signature |
|---|---|---|
| 0 | AddToPerfCounter | `(SharedNet*, NetPerfCounter, Int32) -> void` |
| 1-2 | gap4[8] | reserved |
| 3 | ProcessConnection | `(SharedNet*, ReceiverData*) -> bool` |
| 4 | OnUseTimeTimeout | `(SharedNet*) -> void` |
| 5 | BeforeCheckingSocket | `(SharedNet*) -> void` |
| 6 | ReadAndProcessPackets | `(SharedNet*) -> bool` |
| 7 | ReadNextPacket | `(SharedNet*, UInt32, CNetLayerPacket*) -> Int32` |
| 8 | ProcessPacket | `(SharedNet*, CNetLayerPacket*) -> bool` |
| 9 | VerifyHeader | `(SharedNet*, CNetLayerPacket*) -> bool` |
| 10 | SplitPacketData | `(SharedNet*, CNetLayerPacket*) -> bool` |
| 11 | ProcessNewRemoteInterval | `(SharedNet*, CNetLayerPacket*) -> bool` |
| 12 | ProcessOptionalHeaders | `(SharedNet*, CNetLayerPacket*) -> bool` |
| 13 | ProcessOptionalHeader | `(SharedNet*, COptionalHeader*, CNetLayerPacket*) -> bool` |
| 14 | ProcessBlobFrags | `(SharedNet*, CNetLayerPacket*) -> bool` |
| 15 | SetConnectionState | `(SharedNet*, UInt16, ConnectionState) -> void` |
| 16 | HandleTimeSynch | `(SharedNet*, CTimeSyncHeader*, CNetLayerPacket*) -> void` |
| 17 | HandleNak | `(SharedNet*, CSeqIDListHeader<4096,33>*, CNetLayerPacket*) -> void` |
| 18 | HandlePak | `(SharedNet*, COnePrimHeader<16384,1,UInt32>*, CNetLayerPacket*) -> void` |
| 19 | HandleEmptyAck | `(SharedNet*, CSeqIDListHeader<8192,33>*, CNetLayerPacket*) -> void` |

### `ClientNet`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | SharedNet | SharedNet | embedded base (~34960 bytes) |
| 1 | CClientsideLoginStateHandler | CClientsideLoginStateHandler | |
| 2 | m_CLinkStatusPlugin | CPluginManagerTemplate\<CLinkStatusPlugin\> | |
| 3 | m_LogonData | CLogonData | |
| 4 | m_ConnectionFSM | CAsyncStateMachine | login state machine |
| 5 | m_ReferralQueue | SmartArray\<CReferralQueueEntry\> | |
| 6 | logonRecID_ | UInt16 | |
| 7 | currServerRecID_ | UInt16 | |
| 8 | m_dwCurrentConnectionSequenceNumber | UInt32 | |
| 9 | m_WorldSwitchHistory | CSwitchHistory | |
| 10 | m_LogonSwitchHistory | CSwitchHistory | |
| 11 | logOffSent_ | Byte | |
| 12 | fCurrentlyInGame_ | Byte | |
| 13 | _timeClientSpeedHackDetection | Double | |
| 14 | m_LastDidUseTime | Double | |
| 15 | m_CurrentLinkStatus | CLinkStatusSnapshot | |
| 16 | m_LinkStatusAverages | CLinkStatusAverages | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

#### `ClientNet::CLogonData`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | hCurrentContext | AsyncContext | |
| 1 | timeLastLoginRequestSent | Int32 | |
| 2 | ServerAddr | sockaddr_in | |
| 3 | pNetAuth | NetAuthenticator* | |
| 4 | nRequestsSent | Int32 | |
| 5 | bMyTurn | Byte | |
| 6 | FailureReason | NetError | |

#### `ClientNet::CReferralQueueEntry`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | nAuthsSent | UInt32 | |
| 1 | idServer | UInt16 | |
| 2 | localtimeToSendNextWorldAuth | Double | |
| 3 | ServerAddr | sockaddr_in | |
| 4 | qwCookie | UInt64 | |

### `PacketStatsIncoming`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | cBad | UInt32 | |
| 1 | cMisc | UInt32 | |
| 2 | cAck | UInt32 | |
| 3 | cNak | UInt32 | |
| 4 | cPak | UInt32 | |
| 5 | cHeaderOnly | UInt32 | |
| 6 | cDataOnly | UInt32 | |
| 7 | cHeaderAndData | UInt32 | |

### `CLinkStatusSnapshot`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | RoundTripDelay | Single | |
| 1 | nPktsSent | UInt16 | |
| 2 | nPktsRetransmitted | UInt16 | |
| 3 | nPktsReceived | UInt16 | |
| 4 | nPktsNAKed | UInt16 | |
| 5 | nBytesSent | UInt32 | |
| 6 | nBytesReceived | UInt32 | |
| 7 | TimeSinceLastGotData | Single | |
| 8 | SnapshotDuration | Single | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `PacketController`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | Vtbl* | |
| 1 | net_ | ClientNet* | |
| 2 | recipients_ | RecipientData** | |
| 3 | netQueues_ | NIList\<NetBlob\>** | 12 queues |
| 4 | haveNaks_ | RecipientData* | |
| 5 | FlowControlTimers | PQueueArray\<Double,Int32\> | |
| 6 | lastEmpty_ | Double | |
| 7 | m_curNonEphemeralID | UInt64 | |
| 8 | netInterface_ | NetInterface | embedded |
| 9 | m_pSendBlobCallsCounter | PerfMonCounter\<UInt64\>* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `FlowQueue`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | Vtbl* | |
| 1 | waitingPacketsHead_ | NetPacket* | |
| 2 | waitingPacketsTail_ | NetPacket* | |
| 3 | m_ackList | NIList\<UInt32\> | |
| 4 | m_sentPacketStore | SentPacketStore | |
| 5 | m_emptyAckList | NIList\<UInt32\> | |
| 6 | empties_ | HashTable\<UInt32,Int32\> | |
| 7 | emptyAcks_[116] | fixed UInt32[116] | |
| 8 | emptyNum_ | Int32 | |
| 9 | m_cPacketsSent | Int32 | |
| 10 | m_cPacketsAcked | Int32 | |
| 11 | highestIDSent_ | UInt32 | |
| 12 | addr_ | sockaddr_in | |
| 13 | myRecip_ | RecipientData* | |
| 14 | myReceiverData_ | ReceiverData* | |
| 15 | netID_ | UInt16 | |
| 16 | CurLocalInterval_ | IntervalData | |
| 17 | pqueueSpecial_ | PQueueArray\<UInt32,Int32\> | |
| 18 | intervalTime_ | Double | (Int32ervalTime_ in source) |
| 19 | lastIntervalAcked_ | UInt16 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `ClientFlowQueue`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | FlowQueue | FlowQueue | embedded base |
| 1 | pqueue_ | PQueueArray\<UInt32,Int32\> | |
| 2 | BytesPrevSent_ | Int32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `IntervalData`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | intervalID_ | UInt16 | (Int32ervalID_ in source) |
| 1 | nBytes_ | Int32 | |
| 2 | FlowLevel_ | Int32 | |
| 3 | nPkts_ | Int32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `SentPacketStore`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | m_sentPacketList | NIList\<NetPacket\> | |
| 1 | m_sentNetBlobIDInfo | HashTable\<UInt64,UInt64\> | |

### `Indicator`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | _Vtbl* | |
| 1 | waitingBlobs_ | UI64Hash\<NetBlob\> | |
| 2 | arrivedEphBlobs_ | UI64Hash\<ArrivedEphInfo\> | |
| 3 | firstInfo_ | ArrivedEphInfo* | |
| 4 | flushStamp_ | Double | |

### `ArrivedEphInfo`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | UI64HashData | UI64HashData | embedded |
| 1 | m_next | ArrivedEphInfo* | |
| 2 | m_latestNetBlobID | UInt64 | |
| 3 | m_timeStamp | Double | |

### `CryptoSystem`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | lastIter_ | UInt32 | |
| 1 | seed_ | UInt32 | |
| 2 | pGenerator_ | QTIsaac* | ISAAC PRNG |

### `QTIsaac` (template `<8, UInt32>`)

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | _Vtbl* | |
| 1 | m_rc | Randctx | ISAAC state |

#### `QTIsaac::Randctx`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | randcnt | UInt32 | |
| 1 | randrsl | UInt32* | result array |
| 2 | randmem | UInt32* | memory array |
| 3 | randa | UInt32 | |
| 4 | randb | UInt32 | |
| 5 | randc | UInt32 | |

### `NetKeyExch`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | PackObj | PackObj | embedded |
| 1 | dh_ | PortalDH* | |
| 2 | rnum_ | AC1Legacy.Vlong | private random |
| 3 | fInitialized_ | Int32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `PortalDH`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | shared_base_ | AC1Legacy.Vlong | DH base g |
| 1 | shared_prime_ | AC1Legacy.Vlong | DH prime p |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `AC1Legacy::Vlong`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | PackObj | PackObj | embedded |
| 1 | value | vlong_value* | |
| 2 | negative | Int32 | sign |

### `DatIDStamp`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | _maj_vnum | _GUID | 16 bytes |
| 1 | _min_vnum | UInt32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `ClientNetConfiguration`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | LoggingFunctions | LoggingFunctions | embedded |
| 1 | DesiredInterface | PStringBase\<Char\> | bind interface |
| 2 | dwPort | UInt32 | |
| 3 | bAutoGenerateUniquePort | Int32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CQuickTimer`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | m_dwStart | UInt32 | |
| 1 | m_dwInterval | UInt32 | |

### `LinkStatusHolder`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | CLinkStatusPlugin | CLinkStatusPlugin | embedded |
| 1 | m_eLinkState | LinkStatus | |
| 2 | m_tLastHeardFromCurServer | Double | |
| 3 | m_fConnectionProgress | Single | |
| 4 | m_fPacketLoss | Single | |
| 5 | m_errFinal | NetError | |
| 6 | m_nodropKick | Int32 | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `ClientCommunicationSystem`

Struct fields only (functions are not exported with VAs -- all entries in the comment block were noted as `// idb` without addresses):

| # | field | C# type | notes |
|---|---|---|---|
| 0 | clientSystem | ClientSystem | embedded base |
| 1 | qualityChangeHandler | QualityChangeHandler | stat change callbacks |
| 2 | m_cTurbineRefCount | Turbine_RefCount | |
| 3 | m_hashCommands | IntrusiveHashTable (CmdHashData) | chat command hash |
| 4 | m_strLastCommandLine | PStringBase\<Char\> | |
| 5 | m_strCurrentCommand | PStringBase\<Char\> | |
| 6 | m_idCurrentCommandSource | UInt32 | |
| 7 | m_LastSpamCheck | Int32 | |
| 8 | m_ChatMessageCount | Int32 | |
| 9 | m_strLogName | PStringBase\<Char\> | chat log filename |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

No VAs are available for `ClientCommunicationSystem` methods -- all were in the commented-out `idb` block without delegate addresses.

### `ClientCommunicationSystem__CmdHashData`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | m_hashKey | UInt32 | |
| 1 | m_hashNext | CmdHashData* | intrusive chain |

(Function pointer fields for `func`/`help` are in the C++ struct but not exposed in C#.)

### `QualityRegistrar`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | QualityRegistrarVtbl* | |
| 1 | m_handlers | IntrusiveHashTable\<UInt32,PTR\<QualityHandler\>\> | |
| 2 | m_PlayerQualityHandler | QualityHandler | embedded |
| 3 | m_GlobalQualityHandler | QualityHandler | embedded |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CAsyncStateMachine`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | vfptr | CAsyncStateMachineVtbl* | |
| 1 | m_States | IntrusiveHashList\<Int32,PTR\<CAsyncStateHandler\>\> | |
| 2 | m_iLowState | Int32 | |
| 3 | m_ContextHash | IntrusiveHashList\<AsyncContext,PTR\<CAsyncStateData\>\> | |
| 4 | m_DataNames | AutoGrowHashTable\<PStringBase\<Char\>,UInt32\> | |
| 5 | m_dwNextContextNumber | UInt32 | |
| 6 | m_pTimer | PreciseTimerInstance* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CAsyncStateHandler`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | hash | IntrusiveHashListData\<Int32,Int32\> | intrusive list node |
| 1 | vfptr | CAsyncStateHandlerVtbl* | |
| 2 | m_pMachine | CAsyncStateMachine* | |

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

### `CClientsideLoginStateHandler`

| # | field | C# type | notes |
|---|---|---|---|
| 0 | CAsyncStateHandler | CAsyncStateHandler | embedded base |
| 1 | m_idxRecipientID | UInt32 | context data index |
| 2 | m_idxServerAddr | UInt32 | context data index |
| 3 | m_idxNetAuth | UInt32 | context data index |
| 4 | m_idxFailureReason | UInt32 | context data index |

---

## Functions

### `NetAuthenticator::CGrowBuffer`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Grow | 0x00541240 | 0x141240 | thiscall | `Int32 Grow(CGrowBuffer*, UInt32 new_size)` |
| StreamPack | 0x00541430 | 0x141430 | thiscall | `Int32 StreamPack(CGrowBuffer*, STREAMTYPE, void**, UInt32*)` |

### `NetAuthenticator`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Pack | 0x00541510 | 0x141510 | thiscall | `UInt32 Pack(NetAuthenticator*, void**, UInt32)` |
| __scaDelDtor | 0x00541570 | 0x141570 | thiscall | `void* scalar_deleting_dtor(NetAuthenticator*, UInt32)` |
| SetToAuthType | 0x00541640 | 0x141640 | thiscall | `bool SetToAuthType(NetAuthenticator*, UInt32 dwAuthType, accountID*, UInt32 dwBinaryLen, Char* pData)` |
| StreamPack | 0x005416C0 | 0x1416C0 | thiscall | `Int32 StreamPack(NetAuthenticator*, STREAMTYPE, void**, UInt32*)` |
| __Dtor | 0x00411E10 | 0x011E10 | thiscall | `void ~NetAuthenticator(NetAuthenticator*)` |
| GetPackSize | 0x00541310 | 0x141310 | thiscall | `UInt32 GetPackSize(NetAuthenticator*)` |
| __Ctor | 0x005414A0 | 0x1414A0 | thiscall | `void NetAuthenticator(NetAuthenticator*)` |

### `NetError`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Pack | 0x004117B0 | 0x0117B0 | thiscall | `UInt32 Pack(NetError*, void**, UInt32)` |
| UnPack | 0x00411800 | 0x011800 | thiscall | `Int32 UnPack(NetError*, void**, UInt32)` |
| GetLogString | 0x00412AE0 | 0x012AE0 | thiscall | `PStringBase<UInt16>* GetLogString(NetError*, PStringBase<UInt16>* result)` |

### `SharedNet`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| HandleNak | 0x00543280 | 0x143280 | thiscall | `void HandleNak(SharedNet*, CSeqIDListHeader<4096,33>*, CNetLayerPacket*)` |
| ProcessConnections | 0x005432D0 | 0x1432D0 | thiscall | `bool ProcessConnections(SharedNet*)` |
| ProcessNewRemoteInterval | 0x00544640 | 0x144640 | thiscall | `bool ProcessNewRemoteInterval(SharedNet*, CNetLayerPacket*)` |
| HandleEmptyAck | 0x005454B0 | 0x1454B0 | thiscall | `void HandleEmptyAck(SharedNet*, CSeqIDListHeader<8192,33>*, CNetLayerPacket*)` |
| ReadNextPacket | 0x00543140 | 0x143140 | thiscall | `Int32 ReadNextPacket(SharedNet*, UInt32, CNetLayerPacket*)` |
| ReadAndProcessPackets | 0x005430C0 | 0x1430C0 | thiscall | `bool ReadAndProcessPackets(SharedNet*)` |
| AddToPerfCounter | 0x00543350 | 0x143350 | thiscall | `void AddToPerfCounter(SharedNet*, NetPerfCounter, Int32)` |
| SplitPacketData | 0x005439F0 | 0x1439F0 | thiscall | `bool SplitPacketData(SharedNet*, CNetLayerPacket*)` |
| SeqIDSanityCheck | 0x005445E0 | 0x1445E0 | thiscall | `bool SeqIDSanityCheck(SharedNet*, CNetLayerPacket*)` |
| SendPacket | 0x00542780 | 0x142780 | thiscall | `bool SendPacket(SharedNet*, NetPacket*, ProtoHeader*, sockaddr_in*)` |
| ProcessOptionalHeaders | 0x005425D0 | 0x1425D0 | thiscall | `bool ProcessOptionalHeaders(SharedNet*, CNetLayerPacket*)` |
| ProcessNewSeqNum | 0x00545250 | 0x145250 | thiscall | `bool ProcessNewSeqNum(SharedNet*, CNetLayerPacket*)` |
| ProcessConnection | 0x00545510 | 0x145510 | thiscall | `bool ProcessConnection(SharedNet*, ReceiverData*)` |
| ChecksumHeader | 0x00542570 | 0x142570 | thiscall | `UInt32 ChecksumHeader(SharedNet*, ProtoHeader*)` |
| ProcessBlobFrags | 0x00542630 | 0x142630 | thiscall | `bool ProcessBlobFrags(SharedNet*, CNetLayerPacket*)` |
| HandlePak | 0x00543240 | 0x143240 | thiscall | `void HandlePak(SharedNet*, COnePrimHeader<16384,1,UInt32>*, CNetLayerPacket*)` |
| ProcessNewestSeqNum | 0x00542510 | 0x142510 | thiscall | `void ProcessNewestSeqNum(SharedNet*, CNetLayerPacket*)` |
| __Dtor | 0x005438A0 | 0x1438A0 | thiscall | `void ~SharedNet(SharedNet*)` |
| ProcessPacket | 0x00545350 | 0x145350 | thiscall | `bool ProcessPacket(SharedNet*, CNetLayerPacket*)` |
| UseTime | 0x00543030 | 0x143030 | thiscall | `bool UseTime(SharedNet*)` |
| SendOptionalHeader | 0x00543D20 | 0x143D20 | thiscall | `bool SendOptionalHeader(SharedNet*, COptionalHeader*, sockaddr_in*, ReceiverData*)` |
| ProcessOptionalHeader | 0x00543C30 | 0x143C30 | thiscall | `bool ProcessOptionalHeader(SharedNet*, COptionalHeader*, CNetLayerPacket*)` |
| EnqueueNaks | 0x00544790 | 0x144790 | thiscall | `void EnqueueNaks(SharedNet*, ReceiverData*)` |
| __Ctor | 0x00546A40 | 0x146A40 | thiscall | `void SharedNet(SharedNet*, UInt16 netID)` |
| EnqueuePak | 0x005446D0 | 0x1446D0 | thiscall | `void EnqueuePak(SharedNet*, ReceiverData*)` |
| SetConnectionState | 0x005428A0 | 0x1428A0 | thiscall | `void SetConnectionState(SharedNet*, UInt16, ConnectionState)` |
| SetNakState | 0x00543320 | 0x143320 | thiscall | `ReceiverState SetNakState(SharedNet*, ReceiverData*)` |
| SendBuff | 0x00542650 | 0x142650 | thiscall | `Int32 SendBuff(SharedNet*, _WSABUF*, Int32, sockaddr_in)` |

### `ClientNet`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00546F20 | 0x146F20 | thiscall | `void ClientNet(ClientNet*)` |
| HandleTimeSynch | 0x005448F0 | 0x1448F0 | thiscall | `void HandleTimeSynch(ClientNet*, CTimeSyncHeader*, CNetLayerPacket*)` |
| __scaDelDtor | 0x005468C0 | 0x1468C0 | thiscall | `void* scalar_deleting_dtor(ClientNet*, UInt32)` |
| SendBuff | 0x00542A70 | 0x142A70 | thiscall | `Int32 SendBuff(ClientNet*, _WSABUF*, Int32, sockaddr_in)` |
| VerifyHeader | 0x00543FE0 | 0x143FE0 | thiscall | `bool VerifyHeader(ClientNet*, CNetLayerPacket*)` |
| ProcessReferralQueue | 0x00544DB0 | 0x144DB0 | thiscall | `void ProcessReferralQueue(ClientNet*)` |
| OnContextBegun | 0x00545540 | 0x145540 | thiscall | `void OnContextBegun(ClientNet*, AsyncContext)` |
| ProcessConnections | 0x00546000 | 0x146000 | thiscall | `bool ProcessConnections(ClientNet*)` |
| __Dtor | 0x00546590 | 0x146590 | thiscall | `void ~ClientNet(ClientNet*)` |
| HandleConnectionRequest | 0x00546680 | 0x146680 | thiscall | `void HandleConnectionRequest(ClientNet*, CConnectHeader*, CNetLayerPacket*)` |
| HandleReferral | 0x005468F0 | 0x1468F0 | thiscall | `void HandleReferral(ClientNet*, COnePrimHeader<2048,...,CReferralStruct>*)` |
| EnterWorld | 0x005429D0 | 0x1429D0 | thiscall | `void EnterWorld(ClientNet*)` |
| LogOffServer | 0x00544AB0 | 0x144AB0 | thiscall | `void LogOffServer(ClientNet*)` |
| OnContextEnded | 0x00544880 | 0x144880 | thiscall | `void OnContextEnded(ClientNet*, AsyncContext, AsyncStateMachineStatus)` |
| InitAddresses | 0x005456C0 | 0x1456C0 | thiscall | `NetError* InitAddresses(ClientNet*, NetError*, Char* host, Int32 port, sockaddr_in*, ClientNetConfiguration*)` |
| ProcessPacket | 0x00545CC0 | 0x145CC0 | thiscall | `bool ProcessPacket(ClientNet*, CNetLayerPacket*)` |
| RemoveConnection | 0x00545F80 | 0x145F80 | thiscall | `void RemoveConnection(ClientNet*, UInt16)` |
| OnStateBegun | 0x005429B0 | 0x1429B0 | thiscall | `void OnStateBegun(ClientNet*, AsyncContext)` |
| EndState | 0x00543F40 | 0x143F40 | thiscall | `void EndState(ClientNet*, NetError*)` |
| ProcessConnection | 0x00546010 | 0x146010 | thiscall | `bool ProcessConnection(ClientNet*, ReceiverData*)` |
| UseTime | 0x00543440 | 0x143440 | thiscall | `bool UseTime(ClientNet*)` |
| AddToPerfCounter | 0x00543460 | 0x143460 | thiscall | `void AddToPerfCounter(ClientNet*, NetPerfCounter, Int32)` |
| SendConnectAck | 0x00544CB0 | 0x144CB0 | thiscall | `bool SendConnectAck(ClientNet*, ReceiverData*)` |
| ProcessOptionalHeader | 0x00545D60 | 0x145D60 | thiscall | `bool ProcessOptionalHeader(ClientNet*, COptionalHeader*, CNetLayerPacket*)` |
| NotifyPluginsOfStatusChange | 0x00544190 | 0x144190 | thiscall | `void NotifyPluginsOfStatusChange(ClientNet*, NetStatus, Int32, Int32)` |
| SendLoginRequest | 0x00544B50 | 0x144B50 | thiscall | `bool SendLoginRequest(ClientNet*, sockaddr_in*, NetAuthenticator*)` |
| NotifyPluginsOfHeartbeat | 0x005441E0 | 0x1441E0 | thiscall | `void NotifyPluginsOfHeartbeat(ClientNet*)` |
| HandleServerSwitch | 0x005449E0 | 0x1449E0 | thiscall | `void HandleServerSwitch(ClientNet*, COnePrimHeader<256,96,CServerSwitchStruct>*, CNetLayerPacket*)` |
| LogonUseTime | 0x005455D0 | 0x1455D0 | thiscall | `void LogonUseTime(ClientNet*)` |
| Init | 0x00545BD0 | 0x145BD0 | thiscall | `NetError* Init(ClientNet*, NetError*, Int32 port, Char* host, DatIDStamp*, NetAuthenticator*, ClientNetConfiguration*)` |
| ExitWorldDisconnect | 0x005429E0 | 0x1429E0 | thiscall | `void ExitWorldDisconnect(ClientNet*)` |
| AbortConnection | 0x00543FC0 | 0x143FC0 | thiscall | `void AbortConnection(ClientNet*)` |

### `ReceiverData`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetConnectionStateDuration | 0x005498F0 | 0x1498F0 | thiscall | `Double GetConnectionStateDuration(ReceiverData*)` |
| InitCrypto | 0x00549900 | 0x149900 | thiscall | `void InitCrypto(ReceiverData*, UInt32 seedIn, UInt32 seedOut)` |
| __Ctor | 0x00549990 | 0x149990 | thiscall | `void ReceiverData(ReceiverData*)` |
| __Dtor | 0x005499D0 | 0x1499D0 | thiscall | `void ~ReceiverData(ReceiverData*)` |
| AddNakked | 0x00549DA0 | 0x149DA0 | thiscall | `void AddNakked(ReceiverData*, UInt32 seqNum, UInt32*)` |
| Decrypt | 0x00549880 | 0x149880 | thiscall | `UInt32 Decrypt(ReceiverData*, UInt32, Char*, UInt32, UInt32*)` |
| SetConnectionState | 0x005498D0 | 0x1498D0 | thiscall | `void SetConnectionState(ReceiverData*, ConnectionState)` |
| Init | 0x00549B00 | 0x149B00 | thiscall | `void Init(ReceiverData*, sockaddr_in, UInt32, UInt16, UInt16, UInt16, UInt16, NetKeyExch*, UInt32, UInt32)` |
| Clear | 0x00549B60 | 0x149B60 | thiscall | `void Clear(ReceiverData*)` |
| SharedInit | 0x00549A50 | 0x149A50 | thiscall | `void SharedInit(ReceiverData*, sockaddr_in*, UInt32, UInt16, UInt16, UInt16, UInt16, NetKeyExch*, UInt32, UInt32)` |
| GetNaks | 0x00549C20 | 0x149C20 | thiscall | `Int32 GetNaks(ReceiverData*, UInt32* naks)` |
| AddToQueue | 0x005497C0 | 0x1497C0 | thiscall | `void AddToQueue(ReceiverData*, ReceiverData**, ReceiverData**)` |
| RemoveFromQueue | 0x005497F0 | 0x1497F0 | thiscall | `void RemoveFromQueue(ReceiverData*, ReceiverData**, ReceiverData**)` |
| Encrypt | 0x00549870 | 0x149870 | thiscall | `UInt32 Encrypt(ReceiverData*, UInt32, Char*, UInt32, UInt32*)` |

### `RecipientData`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00547A40 | 0x147A40 | thiscall | `void RecipientData(RecipientData*, UInt16, sockaddr_in, Int32, Single)` |
| __Dtor | 0x00547B00 | 0x147B00 | thiscall | `void ~RecipientData(RecipientData*)` |
| QueueFlush | 0x00547B90 | 0x147B90 | thiscall | `void QueueFlush(RecipientData*, UInt32)` |
| TouchConnection | 0x00547990 | 0x147990 | thiscall | `void TouchConnection(RecipientData*)` |
| IndicateReceivedPacket | 0x005479B0 | 0x1479B0 | thiscall | `Int32 IndicateReceivedPacket(RecipientData*, NetPacket*, UInt32 priority)` |
| EnqueueBlob | 0x005479E0 | 0x1479E0 | thiscall | `void EnqueueBlob(RecipientData*, NetBlob*)` |
| UseTime | 0x00547A00 | 0x147A00 | thiscall | `void UseTime(RecipientData*)` |

### `FlowQueue`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CoalesceData | 0x00548300 | 0x148300 | thiscall | `void CoalesceData(FlowQueue*)` |
| __Dtor | 0x00548E60 | 0x148E60 | thiscall | `void ~FlowQueue(FlowQueue*)` |
| CompileEmptyAcks | 0x00549020 | 0x149020 | thiscall | `void CompileEmptyAcks(FlowQueue*)` |
| EncryptChecksum | 0x00547C70 | 0x147C70 | thiscall | `void EncryptChecksum(FlowQueue*, NetPacket*, UInt32, UInt32*)` |
| EnqueueOptionalHeader | 0x00548230 | 0x148230 | thiscall | `void EnqueueOptionalHeader(FlowQueue*, COptionalHeader*)` |
| __Ctor | 0x00548D40 | 0x148D40 | thiscall | `void FlowQueue(FlowQueue*, sockaddr_in, UInt16, Single)` |
| EnqueueEmptyAck | 0x00548EE0 | 0x148EE0 | thiscall | `void EnqueueEmptyAck(FlowQueue*, UInt32)` |
| DequeueEmptyAck | 0x00548FA0 | 0x148FA0 | thiscall | `Int32 DequeueEmptyAck(FlowQueue*, UInt32*)` |
| __vecDelDtor | 0x00549320 | 0x149320 | thiscall | `void* vector_deleting_dtor(FlowQueue*, UInt32)` |
| Empty | 0x00549580 | 0x149580 | thiscall | `void Empty(FlowQueue*)` |
| IncrementLocalInterval | 0x00547CC0 | 0x147CC0 | thiscall | `void IncrementLocalInterval(FlowQueue*, UInt32)` |
| DequeueAck | 0x00547EB0 | 0x147EB0 | thiscall | `NetPacket* DequeueAck(FlowQueue*)` |
| TransmitNewPackets | 0x00548620 | 0x148620 | thiscall | `bool TransmitNewPackets(FlowQueue*)` |
| Destroy | 0x00549340 | 0x149340 | thiscall | `void Destroy(FlowQueue*)` |
| DequeuePacket | 0x00547C30 | 0x147C30 | thiscall | `NetPacket* DequeuePacket(FlowQueue*, NetPacket**, NetPacket**)` |
| EnqueuePacket | 0x00547F70 | 0x147F70 | thiscall | `void EnqueuePacket(FlowQueue*, NetPacket*, NetPacket**, NetPacket**)` |
| TransmitAcks | 0x00549110 | 0x149110 | thiscall | `bool TransmitAcks(FlowQueue*)` |
| EnqueueAcks | 0x00549440 | 0x149440 | thiscall | `void EnqueueAcks(FlowQueue*, UInt32*, Int32)` |
| FlushSentPackets | 0x00548280 | 0x148280 | thiscall | `void FlushSentPackets(FlowQueue*, UInt32, Int32)` |
| TransmitNaks | 0x005490A0 | 0x1490A0 | thiscall | `bool TransmitNaks(FlowQueue*)` |

### `ClientFlowQueue`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __scaDelDtor | 0x00549680 | 0x149680 | thiscall | `void* scalar_deleting_dtor(ClientFlowQueue*, UInt32)` |
| RecordBytesSent | 0x00547CD0 | 0x147CD0 | thiscall | `void RecordBytesSent(ClientFlowQueue*, Int32)` |
| Enqueue | 0x00548890 | 0x148890 | thiscall | `void Enqueue(ClientFlowQueue*, NetBlob*)` |
| Dequeue | 0x005488E0 | 0x1488E0 | thiscall | `NetBlob* Dequeue(ClientFlowQueue*, Int32)` |
| OnLocalIntervalAck | 0x00548A80 | 0x148A80 | thiscall | `Int32 OnLocalIntervalAck(ClientFlowQueue*, IntervalData*)` |
| IncrementLocalInterval | 0x00548AD0 | 0x148AD0 | thiscall | `void IncrementLocalInterval(ClientFlowQueue*, UInt32)` |
| __Ctor | 0x00549260 | 0x149260 | thiscall | `void ClientFlowQueue(ClientFlowQueue*, sockaddr_in, UInt16, Single)` |
| __Dtor | 0x00549650 | 0x149650 | thiscall | `void ~ClientFlowQueue(ClientFlowQueue*)` |

### `SentPacketStore`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Contains | 0x0054B400 | 0x14B400 | thiscall | `Int32 Contains(SentPacketStore*, UInt32 seqID)` |
| GenerateAck | 0x0054B430 | 0x14B430 | thiscall | `NetPacket* GenerateAck(SentPacketStore*, UInt32 seqID)` |
| __Ctor | 0x0054B690 | 0x14B690 | thiscall | `void SentPacketStore(SentPacketStore*)` |
| __Dtor | 0x0054B6C0 | 0x14B6C0 | thiscall | `void ~SentPacketStore(SentPacketStore*)` |
| AddSentPacket | 0x0054B710 | 0x14B710 | thiscall | `Int32 AddSentPacket(SentPacketStore*, NetPacket*)` |

### `Indicator`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0054ADB0 | 0x14ADB0 | thiscall | `void Indicator(Indicator*)` |
| CheckInPacket | 0x0054B340 | 0x14B340 | thiscall | `void CheckInPacket(Indicator*, NetPacket*, UInt16 sender)` |
| AddArrivedEphInfo | 0x0054AED0 | 0x14AED0 | thiscall | `void AddArrivedEphInfo(Indicator*, ArrivedEphInfo*)` |
| FlushTimedOutEphInfo | 0x0054AF30 | 0x14AF30 | thiscall | `void FlushTimedOutEphInfo(Indicator*)` |

### `ArrivedEphInfo`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| fTimedOut | 0x0054BA40 | 0x14BA40 | thiscall | `bool fTimedOut(ArrivedEphInfo*)` |

### `NetPacket`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| ApplySpecialFrags | 0x00549ED0 | 0x149ED0 | thiscall | `UInt32 ApplySpecialFrags(NetPacket*, ProtoHeader*)` |
| AddToTail | 0x00549F00 | 0x149F00 | thiscall | `void AddToTail(NetPacket*, NetPacket**, NetPacket**)` |
| Remove | 0x00549F80 | 0x149F80 | thiscall | `void Remove(NetPacket*, NetPacket* prev, NetPacket**, NetPacket**)` |
| AddFrag | 0x0054A1A0 | 0x14A1A0 | thiscall | `void AddFrag(NetPacket*, BlobFrag*, UInt16, UInt32)` |
| AddOptionalHeader | 0x00549FC0 | 0x149FC0 | thiscall | `void AddOptionalHeader(NetPacket*, COptionalHeader*)` |
| UpdateTimeSensitiveHeaders | 0x0054A130 | 0x14A130 | thiscall | `bool UpdateTimeSensitiveHeaders(NetPacket*)` |
| CreateForSend | 0x00543760 | 0x143760 | cdecl | `NetPacket* CreateForSend(UInt16 recip)` |
| __Dtor | 0x00543800 | 0x143800 | thiscall | `void ~NetPacket(NetPacket*)` |
| ComputeChecksum | 0x00549E10 | 0x149E10 | thiscall | `void ComputeChecksum(NetPacket*)` |
| AddToHead | 0x00549F30 | 0x149F30 | thiscall | `void AddToHead(NetPacket*, NetPacket**, NetPacket**)` |

### `CNetLayerPacket`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __scaDelDtor | 0x005437E0 | 0x1437E0 | thiscall | `void* scalar_deleting_dtor(CNetLayerPacket*, UInt32)` |
| __Ctor | 0x005AB5F0 | 0x1AB5F0 | thiscall | `void CNetLayerPacket(CNetLayerPacket*)` |
| Clear | 0x005AB6C0 | 0x1AB6C0 | thiscall | `void Clear(CNetLayerPacket*)` |

### `CBufferIterator`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| ReadPrimArray | 0x005AB870 | 0x1AB870 | thiscall | `bool ReadPrimArray(CBufferIterator*, UInt32*, Int32)` |

### `BlobFrag`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CreateForRecv | 0x0054A3C0 | 0x14A3C0 | cdecl | `BlobFrag* CreateForRecv(CBufferIterator*)` |

### `CTimeSyncHeader`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| UpdateTimeSensitivePayload | 0x00547E50 | 0x147E50 | thiscall | `Int32 UpdateTimeSensitivePayload(CTimeSyncHeader*)` |
| CreateFromData | 0x00548190 | 0x148190 | cdecl | `COptionalHeader* CreateFromData(Double time)` |
| CreateFromStream | 0x005ABAB0 | 0x1ABAB0 | cdecl | `COptionalHeader* CreateFromStream(CBufferIterator*)` |

### `CConnectHeader`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CreateFromStream | 0x005ABC40 | 0x1ABC40 | cdecl | `COptionalHeader* CreateFromStream(CBufferIterator*)` |

### `CSeqIDListHeader<8192,33>`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00548130 | 0x148130 | thiscall | `void CSeqIDListHeader(CSeqIDListHeader*, UInt32*, UInt32 nIDs)` |
| CreateFromStream | 0x005ABEA0 | 0x1ABEA0 | cdecl | `COptionalHeader* CreateFromStream(CBufferIterator*)` |

### `CSeqIDListHeader<4096,33>`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CreateFromStream | 0x005ABD60 | 0x1ABD60 | cdecl | `COptionalHeader* CreateFromStream(CBufferIterator*)` |

### `COnePrimHeader<16384,1,UInt32>`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CreateFromStream | 0x005ABE40 | 0x1ABE40 | cdecl | `COptionalHeader* CreateFromStream(CBufferIterator*)` |

### `CryptoSystem`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Dtor | 0x006606A0 | 0x2606A0 | thiscall | `void ~CryptoSystem(CryptoSystem*)` |
| __Ctor | 0x00660BB0 | 0x260BB0 | thiscall | `void CryptoSystem(CryptoSystem*, UInt32 seed)` |
| GetNextCryptoSeed | 0x00660EA0 | 0x260EA0 | thiscall | `UInt32 GetNextCryptoSeed(CryptoSystem*, UInt32 iteration)` |
| EncryptData | 0x00660EE0 | 0x260EE0 | thiscall | `UInt32 EncryptData(CryptoSystem*, UInt32 iteration, Char*, UInt32, UInt32*)` |

### `QTIsaac<8,UInt32>`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| isaac | 0x00660C00 | 0x260C00 | thiscall | `void isaac(QTIsaac*, randctx*)` |
| srand | 0x006606C0 | 0x2606C0 | thiscall | `void srand(QTIsaac*, UInt32, UInt32, UInt32, UInt32*)` |
| __Ctor | 0x00660790 | 0x260790 | thiscall | `void QTIsaac(QTIsaac*, UInt32, UInt32, UInt32)` |
| randinit | 0x00660810 | 0x260810 | thiscall | `void randinit(QTIsaac*, randctx*, bool)` |
| shuffle | 0x00660AC0 | 0x260AC0 | thiscall | `void shuffle(QTIsaac*, UInt32*x8)` |
| __vecDelDtor | 0x00660B80 | 0x260B80 | thiscall | `void* vector_deleting_dtor(QTIsaac*, UInt32)` |

### `NetKeyExch`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| SetPrivateRandom | 0x0054A440 | 0x14A440 | thiscall | `void SetPrivateRandom(NetKeyExch*, vlong*)` |
| __Ctor | 0x0054A4F0 | 0x14A4F0 | thiscall | `void NetKeyExch(NetKeyExch*, PortalDH*)` |

### `PortalDH`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Init | 0x005B1300 | 0x1B1300 | thiscall | `Int32 Init(PortalDH*, vlong* base, vlong* prime)` |

### `DatIDStamp`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Clear | 0x00413960 | 0x013960 | thiscall | `void Clear(DatIDStamp*)` |
| __Ctor | 0x00413980 | 0x013980 | thiscall | `void DatIDStamp(DatIDStamp*)` |
| __Ctor (copy) | 0x004139A0 | 0x0139A0 | thiscall | `void DatIDStamp(DatIDStamp*, DatIDStamp* rhs)` |

### `NetInterface`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005497A0 | 0x1497A0 | thiscall | `void NetInterface(NetInterface*)` |
| GetNonEphemeralID | 0x005497B0 | 0x1497B0 | thiscall | `UInt64 GetNonEphemeralID(NetInterface*)` |

### `QualityRegistrar`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| CallChangeHandler | 0x00694010 | 0x294010 | thiscall | `bool CallChangeHandler(QualityRegistrar*, CWeenieObject*, StatType, UInt32)` |
| RegisterQualityHandler | 0x00694730 | 0x294730 | thiscall | `bool RegisterQualityHandler(QualityRegistrar*, UInt32 iidTarget, StatType, UInt32, QualityChangeHandler*)` |
| __Ctor | 0x006946D0 | 0x2946D0 | thiscall | `void QualityRegistrar(QualityRegistrar*)` |
| __Dtor | 0x00694870 | 0x294870 | thiscall | `void ~QualityRegistrar(QualityRegistrar*)` |
| __vecDelDtor | 0x006948D0 | 0x2948D0 | thiscall | `void* vector_deleting_dtor(QualityRegistrar*, UInt32)` |
| CallRemoveHandler | 0x006940A0 | 0x2940A0 | thiscall | `bool CallRemoveHandler(QualityRegistrar*, CWeenieObject*, StatType, UInt32)` |

### `QualityHandler`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Add | 0x006944F0 | 0x2944F0 | thiscall | `bool Add(QualityHandler*, UInt64 statCode, QualityChangeHandler*)` |
| __Dtor | 0x00694600 | 0x294600 | thiscall | `void ~QualityHandler(QualityHandler*)` |

### `CAsyncStateHandler`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0065ECE0 | 0x25ECE0 | thiscall | `void CAsyncStateHandler(CAsyncStateHandler*, Int32 StateNumber)` |
| GetContextData | 0x0065F230 | 0x25F230 | thiscall | `Int32 GetContextData(CAsyncStateHandler*, AsyncContext, UInt32 dwDataIndex)` |
| SetContextData | 0x0065F240 | 0x25F240 | thiscall | `bool SetContextData(CAsyncStateHandler*, AsyncContext, UInt32, Int32)` |
| RegisterContextDataName | 0x00660210 | 0x260210 | thiscall | `UInt32 RegisterContextDataName(CAsyncStateHandler*, PStringBase<Char>*)` |
| __Dtor | 0x006605B0 | 0x2605B0 | thiscall | `void ~CAsyncStateHandler(CAsyncStateHandler*)` |
| EndStateOK | 0x0065EB50 | 0x25EB50 | thiscall | `AsyncStateMachineStatus EndStateOK(CAsyncStateHandler*, AsyncContext, Int32 NextState)` |

### `CAsyncStateMachine`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| AddStateHandler | 0x0065FC60 | 0x25FC60 | thiscall | `bool AddStateHandler(CAsyncStateMachine*, CAsyncStateHandler*)` |
| __Ctor | 0x00660220 | 0x260220 | thiscall | `void CAsyncStateMachine(CAsyncStateMachine*)` |
| __Dtor | 0x006602C0 | 0x2602C0 | thiscall | `void ~CAsyncStateMachine(CAsyncStateMachine*)` |

### `CClientsideLoginStateHandler`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __vecDelDtor | 0x00543010 | 0x143010 | thiscall | `void* vector_deleting_dtor(CClientsideLoginStateHandler*, UInt32)` |
| OnStateHandlerInit | 0x00545150 | 0x145150 | thiscall | `void OnStateHandlerInit(CClientsideLoginStateHandler*)` |

### `CSpinLock`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Enter | 0x00411140 | 0x011140 | thiscall | `void Enter(CSpinLock*)` |

### `LinkStatusHolder`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetConnectionStatus | 0x004116E0 | 0x0116E0 | thiscall | `Double GetConnectionStatus(LinkStatusHolder*, Int32* bConnected)` |
| OnHeartbeat | 0x00411730 | 0x011730 | thiscall | `void OnHeartbeat(LinkStatusHolder*, CLinkStatusAverages*)` |
| OnNetStatusChange | 0x00411CC0 | 0x011CC0 | thiscall | `void OnNetStatusChange(LinkStatusHolder*, NetStatus, Int32, Int32)` |
| __vecDelDtor | 0x00412E10 | 0x012E10 | thiscall | `void* vector_deleting_dtor(LinkStatusHolder*, UInt32)` |
| GetPacketLossPercentage | 0x004116D0 | 0x0116D0 | thiscall | `Single GetPacketLossPercentage(LinkStatusHolder*)` |

### `CLinkStatusAverages`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00542F40 | 0x142F40 | thiscall | `void CLinkStatusAverages(CLinkStatusAverages*)` |
| GetAveragePacketLoss | 0x005471D0 | 0x1471D0 | thiscall | `Double GetAveragePacketLoss(CLinkStatusAverages*)` |
| AddSnapshot | 0x00547210 | 0x147210 | thiscall | `void AddSnapshot(CLinkStatusAverages*, CLinkStatusSnapshot*)` |
| OnPingResponse | 0x005472F0 | 0x1472F0 | thiscall | `void OnPingResponse(CLinkStatusAverages*, Single)` |
| AddSample (Single) | 0x00547000 | 0x147000 | thiscall | `void CAverager<Single>::AddSample(CAverager<Single>*, Single)` |
| AddSample (UInt16) | 0x00547070 | 0x147070 | thiscall | `void CAverager<UInt16>::AddSample(CAverager<UInt16>*, UInt16)` |
| AddSample (UInt32) | 0x005470E0 | 0x1470E0 | thiscall | `void CAverager<UInt32>::AddSample(CAverager<UInt32>*, UInt32)` |
| AddSample (Double) | 0x00547160 | 0x147160 | thiscall | `void CAverager<Double>::AddSample(CAverager<Double>*, Double)` |

### `PreciseTimerInstance`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __vecDelDtor | 0x0040FC80 | 0x00FC80 | thiscall | `void* vector_deleting_dtor(PreciseTimerInstance*, UInt32)` |
| __Ctor | 0x0040FC40 | 0x00FC40 | thiscall | `void PreciseTimerInstance(PreciseTimerInstance*)` |

### `TimeSource_QueryPerformanceCounter`

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x00411190 | 0x011190 | thiscall | `void TimeSource_QPC(TimeSource_QPC*)` |
| Init | 0x004111B0 | 0x0111B0 | thiscall | `void Init(TimeSource_QPC*)` |
| ComputeElapsedTime | 0x00411280 | 0x011280 | thiscall | `Double ComputeElapsedTime(TimeSource_QPC*, bool updateInternal)` |

---

## Notes / Gotchas

- **`ClientCommunicationSystem` has no verified VAs.** Every method listed in its section was inside a commented-out `/* ... */` block in the C# source, annotated `// idb` -- meaning addresses were not resolved at bind time. Use only the struct-field layout from this file; do not call any function by a hardcoded address.

- **Packet crypto pipeline:** `ReceiverData` holds two `CryptoSystem*` (one in, one out). `CryptoSystem` uses `QTIsaac<8,UInt32>` (ISAAC PRNG). Call chain for an outgoing packet: `FlowQueue::EncryptChecksum` -> `ReceiverData::Encrypt` -> `CryptoSystem::EncryptData`.

- **Connection handshake:** `CConnectData` carries `ServerTime`, `qwCookie`, `NetID`, and both crypto seeds. Seeds are handed to `ReceiverData::InitCrypto`. `ClientNet::SendLoginRequest` initiates login; `ClientNet::HandleConnectionRequest` processes the server reply.

- **`SharedNet::s_pNet`** at VA 0x00846F18 / RVA 0x446F18 is a pointer-to-pointer. Dereference once to get the `SharedNet`, then `SharedNet.netID_` (at +0x0E from struct base after the gap).

- **Server switch flow:** `ClientNet::HandleServerSwitch` processes `COnePrimHeader<256,96,CServerSwitchStruct>` containing a `CTimestamp<UInt32>` sequence number and `ServerSwitchType`. `HandleReferral` queues the new world address into `m_ReferralQueue` as `CReferralQueueEntry` entries.

- **`IntervalData::intervalID_`** is named `Int32ervalID_` (a typo in the Chorizite source) -- use the correct C++ name `intervalID_` / `Int32erval_` when cross-referencing.

// Compile the canonical Core/Json rendition parser into the pre-mount bootstrap
// module as an internal implementation. The source excludes its UObject-dependent
// cache helpers under this flag; MattekarRendition compiles the ordinary exported
// copy. Keeping one parser source prevents bootstrap/runtime contract drift.
#include "MattekarRenditionParserClone.h"

#define MATTEKAR_BOOTSTRAP_PARSER_ONLY 1
#define FMattekarRenditionCatalog FMattekarBootstrapRenditionCatalog
#define FMattekarRenditionRecords FMattekarBootstrapRenditionRecords
#define FMattekarRenditionAuthorityPolicySummary FMattekarBootstrapRenditionAuthorityPolicySummary
#define FMattekarRepresentationPlannerV1 FMattekarBootstrapRepresentationPlannerV1
#define FMattekarRepresentationPolicyV1 FMattekarBootstrapRepresentationPolicyV1
#define FMattekarRendererCapabilityV1 FMattekarBootstrapRendererCapabilityV1
#define IsUtf8 MattekarParserIsUtf8
#define IsValidJsonString MattekarParserIsValidJsonString
#define DecodeHex32 MattekarParserDecodeHex32
#define MaxRecordBytes MattekarParserMaxRecordBytes
// The split moved the shared parser helpers into namespace MattekarRenditionCatalogPrivate
// and MattekarRenditionRecordsPrivate (external linkage). Rename them for the bootstrap clone
// so a monolithic link cannot collide these definitions with, or bind them to, the ordinary
// MattekarRendition module's copy -- the clone must stay independent (they were file-local
// anonymous-namespace symbols before).
#define MattekarRenditionCatalogPrivate MattekarBootstrapRenditionCatalogPrivate
#define MattekarRenditionRecordsPrivate MattekarBootstrapRenditionRecordsPrivate
#include "../../MattekarRendition/Private/MattekarRepresentationPlanning.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionCatalogUtilities.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionCatalogFormat.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionCatalog.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionRecordsUtilities.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionRecords.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionProviderPlanFixture.cpp"
#include "../../MattekarRendition/Private/MattekarRenditionCachePolicy.cpp"
#undef MattekarRenditionRecordsPrivate
#undef MattekarRenditionCatalogPrivate
#undef MaxRecordBytes
#undef DecodeHex32
#undef IsValidJsonString
#undef IsUtf8
#undef FMattekarRendererCapabilityV1
#undef FMattekarRepresentationPolicyV1
#undef FMattekarRepresentationPlannerV1
#undef FMattekarRenditionAuthorityPolicySummary
#undef FMattekarRenditionRecords
#undef FMattekarRenditionCatalog

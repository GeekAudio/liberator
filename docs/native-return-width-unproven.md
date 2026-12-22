# Native return width: names that stay UNPROVEN

Source: tools/retwidth/census_native.py over the five Spotlight images plus the x86 cache regions (PC, macOS 27.2), binaries mds, mds_stores, mdworker_shared, mdworker.
Stubs: 1898 of 2360 named (80%); 462 unnamed (libsystem_kernel, libsystem_platform, libsystem_pthread text not in cache_segments.txt).
Tally of imported untyped names exported by the dumps (226): FULL 108, N8 9 (all in the 8-bit tables), UNK 87, data symbols not scanned 22. N16, AH: none.

UNK means the scanner could not prove a width from the bytes. None of these is claimed safe or unsafe. Reasons: ENTRY (no entry block), CALLEE_UNK (callee behind an unnamed stub or undeclared image), OUTCALL (callee outside the dumps), INDIRECT/ICALL (computed jump or call), WINDOW, THUNK.

| count | reason | names |
|---|---|---|
| 16 | CALLEE_UNK,ENTRY | SIBulkDeleteAttributes, SIHealthCheckFiles, SIIndexInactive, SIIndexingFullyCaughtUp, SIPossibleMoves, SIPossibleMovesBulk |
| 14 | ENTRY | MDSLogParseLogArrayDictionary, SICrashStringInit, SIQuerySetUniqueId, SIResultQueueGetLastPollTime, SIResultQueueRelease, SIUserCtxSetEntitlementsUID |
| 12 | CALLEE_UNK | SICloseIndex, SINotePermChange, SIPreHeatPermissions, SIQueryAddResults, SIRecomputeSizes, _SIIssueFlush |
| 6 | OUTCALL | MDSLogSubsumeNSLog, MDSQueueRegistryRetireToken, SISetDefaultSchemaData, mds_async, mds_async_with_cancel_call, mds_concurrent |
| 4 | INDIRECT | SIExecuteQuery, SIPersistentIDStoreCheckAccessAndScopesForOIDs, SIPersistentIDStoreCheckSandboxForOIDs, SIPersistentIDStoreGetTimeMachinePath |
| 4 | C,INDIRECT | SIPersistentIDStoreGetFastPathForOid, SIPersistentIDStoreGetOIDForCPath, SIPersistentIDStoreGetRealPathForOid, SIPersistentIDStoreSetRootPath2 |
| 4 | ENTRY,FULL | SISetLogging, SIUserCtxSetArgumentDictionary, _MDSimpleQueryDeallocate, _SIIssueLiveQueryDump |
| 3 | WINDOW | MDSLogLoadLogLevelsFromDefaults, SISyncIndexVaccuumIfNeeded, _MDCreateSimpleQueryEvaluator |
| 3 | CALLEE_UNK,FULL | _MDPlistContainerAddObject, _SIIssueSplit, qsort_oids |
| 3 | ICALL | mds_qos_async, mds_qos_async_with_cancel_call, mds_qos_sync |
| 2 | CALLEE_UNK,INDIRECT | SICalculateSize, SISynchedOp |
| 2 | FULL,INDIRECT | SIGetMaxTransactionID, SIPersistentIDStoreRename |
| 2 | CALLEE_UNK,OUTCALL | mds_propagating_async, mds_propagating_async_with_cancel_call |
| 1 | FULL,INDIRECT,THUNK | MDHash |
| 1 | C,CALLEE_UNK | MDMeCardHash |
| 1 | FULL,INDIRECT,N8 | SIPersistentIDStoreClose |
| 1 | FULL,ICALL | SIPersistentIDStoreGetParentForOid |
| 1 | ENTRY,INDIRECT | SIPersistentIDStoreSetOIDForCPath |
| 1 | ENTRY,FULL,N8 | SIQuerySetBatchingParameters |
| 1 | ENTRY,INDIRECT,THUNK | SIResultBatchFree |
| 1 | ENTRY,ICALL | SIResultQueueCancel |
| 1 | CALLEE_UNK,FULL,INDIRECT | SIShutdownIndex |
| 1 | CALLEE_UNK,ENTRY,N8,OUTCALL | SITransferAttributes |
| 1 | FULL,N8,OUTCALL | _SIQuerySetTMNameSpaces |
| 1 | CALLEE_UNK,ENTRY,OUTCALL | _SITriggerReopenIndex |

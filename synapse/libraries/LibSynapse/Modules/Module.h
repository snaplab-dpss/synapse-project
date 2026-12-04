#pragma once

#include <LibBDD/BDD.h>
#include <LibSynapse/Visitor.h>

// For debugging
#include <LibCore/Debug.h>
#include <LibSynapse/Visualizers/ProfilerVisualizer.h>

#include <string>

namespace LibSynapse {

using LibBDD::BDDNode;

class EP;
class EPNode;
enum class TargetType;

enum class ModuleType {
  InvalidModule,

  // ========================================
  // Tofino
  // ========================================

  Tofino_Ignore,
  Tofino_SendToController,
  Tofino_Forward,
  Tofino_Drop,
  Tofino_Broadcast,
  Tofino_Recirculate,
  Tofino_SendToEgress,
  Tofino_If,
  Tofino_Then,
  Tofino_Else,
  Tofino_ParserExtraction,
  Tofino_ParserCondition,
  Tofino_ParserReject,
  Tofino_ModifyHeader,
  Tofino_ChecksumUpdate,
  Tofino_MapTableLookup,
  Tofino_MapSetTableLookup,
  Tofino_GuardedMapTableLookup,
  Tofino_GuardedMapTableGuardCheck,
  Tofino_VectorTableLookup,
  Tofino_DchainTableLookup,
  Tofino_VectorRegisterLookup,
  Tofino_VectorRegisterUpdate,
  Tofino_VectorRegisterModify,
  Tofino_VectorRegisterReadConditionalUpdate,
  Tofino_VectorRegisterReadConditionalUpdateSingleAction,
  Tofino_VectorRegisterReadConditionalIncrement,
  Tofino_FCFSCachedTableRead,
  Tofino_FCFSCachedTableReadInsert,
  Tofino_FCFSCachedTableInsert,
  Tofino_FCFSCachedTableIsIndexAllocated,
  Tofino_FCFSCachedSetRead,
  Tofino_FCFSCachedSetReadInsert,
  Tofino_FCFSCachedSetInsert,
  Tofino_MeterUpdate,
  Tofino_HHTableRead,
  Tofino_HHTableOutOfBandUpdate,
  Tofino_IntegerAllocatorRejuvenate,
  Tofino_IntegerAllocatorAllocate,
  Tofino_IntegerAllocatorIsAllocated,
  Tofino_CMSQuery,
  Tofino_CMSIncrement,
  Tofino_CMSIncAndQuery,
  Tofino_BloomFilterQuery,
  Tofino_BloomFilterSet,
  Tofino_BloomFilterQueryAndSet,
  Tofino_LPMLookup,
  Tofino_CacheTableLookup,
  Tofino_CacheTablePut,
  Tofino_DecisionTreePredict,
  Tofino_DnsGetResponse,
  Tofino_CuckooHashTableReadWrite,
  Tofino_HashObj,
  Tofino_Crc32HasherHash,
  Tofino_VectorIncOrSwap,
  Tofino_CountTrailingZeros,
  Tofino_ApproximateSquare,
  Tofino_MinMax,
  Tofino_FindFirstSetBit,
  Tofino_PowerOfTwo,
  Tofino_Ln,
  Tofino_Divide,
  Tofino_ArithmeticOp,
  Tofino_RotateLeft,
  Tofino_RotateLeftShifts,

  // ========================================
  // Controller
  // ========================================

  Controller_Ignore,
  Controller_ParseHeader,
  Controller_DnsGetResponse,
  Controller_ModifyHeader,
  Controller_ChecksumUpdate,
  Controller_If,
  Controller_Then,
  Controller_Else,
  Controller_Forward,
  Controller_Broadcast,
  Controller_Drop,
  Controller_AbortTransaction,

  Controller_DataplaneMapTableAllocate,
  Controller_DataplaneMapTableLookup,
  Controller_DataplaneMapTableUpdate,
  Controller_DataplaneMapTableDelete,
  Controller_DataplaneMapSetTableAllocate,
  Controller_DataplaneMapSetTableLookup,
  Controller_DataplaneMapSetTableUpdate,
  Controller_DataplaneMapSetTableInsert,
  Controller_DataplaneMapSetTableDelete,
  Controller_DataplaneVectorTableAllocate,
  Controller_DataplaneVectorTableLookup,
  Controller_DataplaneVectorTableUpdate,
  Controller_DataplaneDchainTableAllocate,
  Controller_DataplaneDchainTableIsIndexAllocated,
  Controller_DataplaneDchainTableAllocateNewIndex,
  Controller_DataplaneDchainTableFreeIndex,
  Controller_DataplaneDchainTableRefreshIndex,
  Controller_DataplaneVectorRegisterAllocate,
  Controller_DataplaneVectorRegisterLookup,
  Controller_DataplaneVectorRegisterUpdate,
  Controller_DataplaneVectorIncOrSwap,
  Controller_VectorIncOrSwap,
  Controller_VectorPeriodicClear,
  Controller_Crc32HasherInit,
  Controller_Crc32HasherHash,
  Controller_DataplaneFCFSCachedTableAllocate,
  Controller_DataplaneFCFSCachedTableRead,
  Controller_DataplaneFCFSCachedTableWrite,
  Controller_DataplaneFCFSCachedTableAllocateAndWrite,
  Controller_DataplaneFCFSCachedTableIsIndexAllocated,
  Controller_DataplaneFCFSCachedSetAllocate,
  Controller_DataplaneFCFSCachedSetRead,
  Controller_DataplaneFCFSCachedSetWrite,
  Controller_DataplaneFCFSCachedSetAllocateAndWrite,
  Controller_DataplaneHHTableAllocate,
  Controller_DataplaneHHTableRead,
  Controller_DataplaneHHTableUpdate,
  Controller_DataplaneHHTableDelete,
  Controller_DataplaneHHTableIsIndexAllocated,
  Controller_DataplaneHHTableOutOfBandUpdate,
  Controller_DataplaneIntegerAllocatorAllocate,
  Controller_DataplaneIntegerAllocatorFreeIndex,
  Controller_DataplaneMeterAllocate,
  Controller_DataplaneMeterInsert,
  Controller_DataplaneMeterIsTracing,
  Controller_DataplaneLPMAllocate,
  Controller_DataplaneLPMUpdate,
  Controller_DataplaneLPMLookup,
  Controller_LPMAllocate,
  Controller_LPMUpdate,
  Controller_LPMLookup,
  Controller_DataplaneCacheTableAllocate,
  Controller_DataplaneCacheTableLookup,
  Controller_DataplaneCacheTablePut,
  Controller_CacheAllocate,
  Controller_CacheGet,
  Controller_CachePut,
  Controller_DataplaneDecisionTreeAllocate,
  Controller_DataplaneDecisionTreeFromFile,
  Controller_DataplaneDecisionTreePredict,
  Controller_DecisionTreeAllocate,
  Controller_DecisionTreeFromFile,
  Controller_DecisionTreePredict,
  Controller_DataplaneGuardedMapTableAllocate,
  Controller_DataplaneGuardedMapTableLookup,
  Controller_DataplaneGuardedMapTableUpdate,
  Controller_DataplaneGuardedMapTableDelete,
  Controller_DataplaneGuardedMapTableGuardCheck,
  Controller_DataplaneCMSAllocate,
  Controller_DataplaneCMSQuery,
  Controller_DataplaneBloomFilterAllocate,
  Controller_DataplaneBloomFilterQuery,
  Controller_DataplaneBloomFilterSet,
  Controller_DataplaneCuckooHashTableAllocate,
  Controller_DataplaneExpireItemsSingleMapIteratively,

  Controller_DchainAllocate,
  Controller_DchainAllocateNewIndex,
  Controller_DchainRejuvenateIndex,
  Controller_DchainIsIndexAllocated,
  Controller_DchainFreeIndex,
  Controller_VectorAllocate,
  Controller_VectorRead,
  Controller_VectorWrite,
  Controller_MapAllocate,
  Controller_MapGet,
  Controller_MapPut,
  Controller_MapErase,
  Controller_ChtAllocate,
  Controller_ChtFindBackend,
  Controller_HashObj,
  Controller_FindFirstSetBit,
  Controller_CountTrailingZeros,
  Controller_ApproximateSquare,
  Controller_Max,
  Controller_Min,
  Controller_PowerOfTwo,
  Controller_Divide,
  Controller_Ln,
  Controller_ArithmeticOp,
  Controller_RotateLeft,
  Controller_TokenBucketAllocate,
  Controller_TokenBucketIsTracing,
  Controller_TokenBucketTrace,
  Controller_TokenBucketUpdateAndCheck,
  Controller_TokenBucketExpire,
  Controller_CMSAllocate,
  Controller_CMSUpdate,
  Controller_CMSQuery,
  Controller_CMSIncrement,
  Controller_CMSCountMin,
  Controller_BloomFilterAllocate,
  Controller_BloomFilterQuery,
  Controller_BloomFilterSet,

  // ========================================
  // x86
  // ========================================

  x86_Ignore,
  x86_If,
  x86_Then,
  x86_Else,
  x86_Forward,
  x86_Drop,
  x86_Broadcast,
  x86_ParseHeader,
  x86_ModifyHeader,
  x86_ChecksumUpdate,
  x86_MapGet,
  x86_MapPut,
  x86_MapErase,
  x86_VectorRead,
  x86_VectorWrite,
  x86_DchainAllocateNewIndex,
  x86_DchainRejuvenateIndex,
  x86_DchainIsIndexAllocated,
  x86_DchainFreeIndex,
  x86_CMSIncrement,
  x86_CMSCountMin,
  x86_CMSPeriodicCleanup,
  x86_ExpireItemsSingleMap,
  x86_ExpireItemsSingleMapIteratively,
  x86_ChtFindBackend,
  x86_HashObj,
  x86_Crc32HasherHash,
  x86_VectorIncOrSwap,
  x86_VectorPeriodicClear,
  x86_TokenBucketIsTracing,
  x86_TokenBucketTrace,
  x86_TokenBucketUpdateAndCheck,
  x86_TokenBucketExpire,
};

inline std::ostream &operator<<(std::ostream &os, ModuleType type) {
  switch (type) {
  case ModuleType::InvalidModule:
    os << "InvalidModule";
    break;
  case ModuleType::Tofino_SendToController:
    os << "Tofino_SendToController";
    break;
  case ModuleType::Tofino_Ignore:
    os << "Tofino_Ignore";
    break;
  case ModuleType::Tofino_If:
    os << "Tofino_If";
    break;
  case ModuleType::Tofino_ParserExtraction:
    os << "Tofino_ParserExtraction";
    break;
  case ModuleType::Tofino_ParserCondition:
    os << "Tofino_ParserCondition";
    break;
  case ModuleType::Tofino_ParserReject:
    os << "Tofino_ParserReject";
    break;
  case ModuleType::Tofino_Then:
    os << "Tofino_Then";
    break;
  case ModuleType::Tofino_Else:
    os << "Tofino_Else";
    break;
  case ModuleType::Tofino_Forward:
    os << "Tofino_Forward";
    break;
  case ModuleType::Tofino_Drop:
    os << "Tofino_Drop";
    break;
  case ModuleType::Tofino_Broadcast:
    os << "Tofino_Broadcast";
    break;
  case ModuleType::Tofino_ModifyHeader:
    os << "Tofino_ModifyHeader";
    break;
  case ModuleType::Tofino_ChecksumUpdate:
    os << "Tofino_ChecksumUpdate";
    break;
  case ModuleType::Tofino_MapTableLookup:
    os << "Tofino_MapTableLookup";
    break;
  case ModuleType::Tofino_MapSetTableLookup:
    os << "Tofino_MapSetTableLookup";
    break;
  case ModuleType::Tofino_GuardedMapTableLookup:
    os << "Tofino_GuardedMapTableLookup";
    break;
  case ModuleType::Tofino_GuardedMapTableGuardCheck:
    os << "Tofino_GuardedMapTableGuardCheck";
    break;
  case ModuleType::Tofino_DchainTableLookup:
    os << "Tofino_DchainTableLookup";
    break;
  case ModuleType::Tofino_VectorTableLookup:
    os << "Tofino_VectorTableLookup";
    break;
  case ModuleType::Tofino_VectorRegisterLookup:
    os << "Tofino_VectorRegisterLookup";
    break;
  case ModuleType::Tofino_VectorRegisterUpdate:
    os << "Tofino_VectorRegisterUpdate";
    break;
  case ModuleType::Tofino_VectorRegisterModify:
    os << "Tofino_VectorRegisterModify";
    break;
  case ModuleType::Tofino_VectorRegisterReadConditionalUpdate:
    os << "Tofino_VectorRegisterReadConditionalUpdate";
    break;
  case ModuleType::Tofino_VectorRegisterReadConditionalIncrement:
    os << "Tofino_VectorRegisterReadConditionalIncrement";
    break;
  case ModuleType::Tofino_VectorRegisterReadConditionalUpdateSingleAction:
    os << "Tofino_VectorRegisterReadConditionalUpdateSingleAction";
    break;
  case ModuleType::Tofino_FCFSCachedTableRead:
    os << "Tofino_FCFSCachedTableRead";
    break;
  case ModuleType::Tofino_FCFSCachedTableReadInsert:
    os << "Tofino_FCFSCachedTableReadInsert";
    break;
  case ModuleType::Tofino_FCFSCachedTableInsert:
    os << "Tofino_FCFSCachedTableInsert";
    break;
  case ModuleType::Tofino_FCFSCachedTableIsIndexAllocated:
    os << "Tofino_FCFSCachedTableIsIndexAllocated";
    break;
  case ModuleType::Tofino_FCFSCachedSetRead:
    os << "Tofino_FCFSCachedSetRead";
    break;
  case ModuleType::Tofino_FCFSCachedSetReadInsert:
    os << "Tofino_FCFSCachedSetReadInsert";
    break;
  case ModuleType::Tofino_FCFSCachedSetInsert:
    os << "Tofino_FCFSCachedSetInsert";
    break;
  case ModuleType::Tofino_MeterUpdate:
    os << "Tofino_MeterUpdate";
    break;
  case ModuleType::Tofino_HHTableRead:
    os << "Tofino_HHTableRead";
    break;
  case ModuleType::Tofino_HHTableOutOfBandUpdate:
    os << "Tofino_HHTableOutOfBandUpdate";
    break;
  case ModuleType::Tofino_IntegerAllocatorRejuvenate:
    os << "Tofino_IntegerAllocatorRejuvenate";
    break;
  case ModuleType::Tofino_IntegerAllocatorAllocate:
    os << "Tofino_IntegerAllocatorAllocate";
    break;
  case ModuleType::Tofino_IntegerAllocatorIsAllocated:
    os << "Tofino_IntegerAllocatorIsAllocated";
    break;
  case ModuleType::Tofino_CMSQuery:
    os << "Tofino_CMSQuery";
    break;
  case ModuleType::Tofino_CMSIncrement:
    os << "Tofino_CMSIncrement";
    break;
  case ModuleType::Tofino_CMSIncAndQuery:
    os << "Tofino_CMSIncAndQuery";
    break;
  case ModuleType::Tofino_BloomFilterQuery:
    os << "Tofino_BloomFilterQuery";
    break;
  case ModuleType::Tofino_BloomFilterSet:
    os << "Tofino_BloomFilterSet";
    break;
  case ModuleType::Tofino_BloomFilterQueryAndSet:
    os << "Tofino_BloomFilterQueryAndSet";
    break;
  case ModuleType::Tofino_Recirculate:
    os << "Tofino_Recirculate";
    break;
  case ModuleType::Tofino_SendToEgress:
    os << "Tofino_SendToEgress";
    break;
  case ModuleType::Tofino_LPMLookup:
    os << "Tofino_LPMLookup";
    break;
  case ModuleType::Tofino_CacheTableLookup:
    os << "Tofino_CacheTableLookup";
    break;
  case ModuleType::Tofino_CacheTablePut:
    os << "Tofino_CacheTablePut";
    break;
  case ModuleType::Tofino_DecisionTreePredict:
    os << "Tofino_DecisionTreePredict";
    break;
  case ModuleType::Tofino_DnsGetResponse:
    os << "Tofino_DnsGetResponse";
    break;
  case ModuleType::Tofino_CuckooHashTableReadWrite:
    os << "Tofino_CuckooHashTableReadWrite";
    break;
  case ModuleType::Tofino_HashObj:
    os << "Tofino_HashObj";
    break;
  case ModuleType::Tofino_Crc32HasherHash:
    os << "Tofino_Crc32HasherHash";
    break;
  case ModuleType::Tofino_VectorIncOrSwap:
    os << "Tofino_VectorIncOrSwap";
    break;
  case ModuleType::Tofino_CountTrailingZeros:
    os << "Tofino_CountTrailingZeros";
    break;
  case ModuleType::Tofino_ApproximateSquare:
    os << "Tofino_ApproximateSquare";
    break;
  case ModuleType::Tofino_MinMax:
    os << "Tofino_MinMax";
    break;
  case ModuleType::Tofino_FindFirstSetBit:
    os << "Tofino_FindFirstSetBit";
    break;
  case ModuleType::Tofino_PowerOfTwo:
    os << "Tofino_PowerOfTwo";
    break;
  case ModuleType::Tofino_ArithmeticOp:
    os << "Tofino_ArithmeticOp";
    break;
  case ModuleType::Tofino_RotateLeft:
    os << "Tofino_RotateLeft";
    break;
  case ModuleType::Tofino_RotateLeftShifts:
    os << "Tofino_RotateLeftShifts";
    break;
  case ModuleType::Tofino_Ln:
    os << "Tofino_Ln";
    break;
  case ModuleType::Tofino_Divide:
    os << "Tofino_Divide";
    break;
  case ModuleType::Controller_Ignore:
    os << "Controller_Ignore";
    break;
  case ModuleType::Controller_ParseHeader:
    os << "Controller_ParseHeader";
    break;
  case ModuleType::Controller_DnsGetResponse:
    os << "Controller_DnsGetResponse";
    break;
  case ModuleType::Controller_ModifyHeader:
    os << "Controller_ModifyHeader";
    break;
  case ModuleType::Controller_ChecksumUpdate:
    os << "Controller_ChecksumUpdate";
    break;
  case ModuleType::Controller_If:
    os << "Controller_If";
    break;
  case ModuleType::Controller_Then:
    os << "Controller_Then";
    break;
  case ModuleType::Controller_Else:
    os << "Controller_Else";
    break;
  case ModuleType::Controller_Forward:
    os << "Controller_Forward";
    break;
  case ModuleType::Controller_Broadcast:
    os << "Controller_Broadcast";
    break;
  case ModuleType::Controller_Drop:
    os << "Controller_Drop";
    break;
  case ModuleType::Controller_AbortTransaction:
    os << "Controller_AbortTransaction";
    break;
  case ModuleType::Controller_DataplaneMapTableAllocate:
    os << "Controller_DataplaneMapTableAllocate";
    break;
  case ModuleType::Controller_DataplaneMapTableLookup:
    os << "Controller_DataplaneMapTableLookup";
    break;
  case ModuleType::Controller_DataplaneMapTableUpdate:
    os << "Controller_DataplaneMapTableUpdate";
    break;
  case ModuleType::Controller_DataplaneMapTableDelete:
    os << "Controller_DataplaneMapTableDelete";
    break;
  case ModuleType::Controller_DataplaneMapSetTableAllocate:
    os << "Controller_DataplaneMapSetTableAllocate";
    break;
  case ModuleType::Controller_DataplaneMapSetTableLookup:
    os << "Controller_DataplaneMapSetTableLookup";
    break;
  case ModuleType::Controller_DataplaneMapSetTableUpdate:
    os << "Controller_DataplaneMapSetTableUpdate";
    break;
  case ModuleType::Controller_DataplaneMapSetTableInsert:
    os << "Controller_DataplaneMapSetTableInsert";
    break;
  case ModuleType::Controller_DataplaneMapSetTableDelete:
    os << "Controller_DataplaneMapSetTableDelete";
    break;
  case ModuleType::Controller_DataplaneGuardedMapTableAllocate:
    os << "Controller_DataplaneGuardedMapTableAllocate";
    break;
  case ModuleType::Controller_DataplaneGuardedMapTableLookup:
    os << "Controller_DataplaneGuardedMapTableLookup";
    break;
  case ModuleType::Controller_DataplaneGuardedMapTableUpdate:
    os << "Controller_DataplaneGuardedMapTableUpdate";
    break;
  case ModuleType::Controller_DataplaneGuardedMapTableDelete:
    os << "Controller_DataplaneGuardedMapTableDelete";
    break;
  case ModuleType::Controller_DataplaneGuardedMapTableGuardCheck:
    os << "Controller_DataplaneGuardedMapTableGuardCheck";
    break;
  case ModuleType::Controller_DataplaneDchainTableAllocate:
    os << "Controller_DataplaneDchainTableAllocate";
    break;
  case ModuleType::Controller_DataplaneDchainTableIsIndexAllocated:
    os << "Controller_DataplaneDchainTableIsIndexAllocated";
    break;
  case ModuleType::Controller_DataplaneDchainTableAllocateNewIndex:
    os << "Controller_DataplaneDchainTableAllocateNewIndex";
    break;
  case ModuleType::Controller_DataplaneDchainTableFreeIndex:
    os << "Controller_DataplaneDchainTableFreeIndex";
    break;
  case ModuleType::Controller_DataplaneDchainTableRefreshIndex:
    os << "Controller_DataplaneDchainTableRefreshIndex";
    break;
  case ModuleType::Controller_DataplaneVectorTableAllocate:
    os << "Controller_DataplaneVectorTableAllocate";
    break;
  case ModuleType::Controller_DataplaneVectorTableLookup:
    os << "Controller_DataplaneVectorTableLookup";
    break;
  case ModuleType::Controller_DataplaneVectorTableUpdate:
    os << "Controller_DataplaneVectorTableUpdate";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedTableAllocate:
    os << "Controller_DataplaneFCFSCachedTableAllocate";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedTableRead:
    os << "Controller_DataplaneFCFSCachedTableRead";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedTableWrite:
    os << "Controller_DataplaneFCFSCachedTableWrite";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedTableAllocateAndWrite:
    os << "Controller_DataplaneFCFSCachedTableAllocateAndWrite";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedTableIsIndexAllocated:
    os << "Controller_DataplaneFCFSCachedTableIsIndexAllocated";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedSetAllocate:
    os << "Controller_DataplaneFCFSCachedSetAllocate";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedSetRead:
    os << "Controller_DataplaneFCFSCachedSetRead";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedSetWrite:
    os << "Controller_DataplaneFCFSCachedSetWrite";
    break;
  case ModuleType::Controller_DataplaneFCFSCachedSetAllocateAndWrite:
    os << "Controller_DataplaneFCFSCachedSetAllocateAndWrite";
    break;
  case ModuleType::Controller_DataplaneHHTableAllocate:
    os << "Controller_DataplaneHHTableAllocate";
    break;
  case ModuleType::Controller_DataplaneHHTableRead:
    os << "Controller_DataplaneHHTableRead";
    break;
  case ModuleType::Controller_DataplaneHHTableUpdate:
    os << "Controller_DataplaneHHTableUpdate";
    break;
  case ModuleType::Controller_DataplaneHHTableIsIndexAllocated:
    os << "Controller_DataplaneHHTableIsIndexAllocated";
    break;
  case ModuleType::Controller_DataplaneHHTableOutOfBandUpdate:
    os << "Controller_DataplaneHHTableOutOfBandUpdate";
    break;
  case ModuleType::Controller_DataplaneHHTableDelete:
    os << "Controller_DataplaneHHTableDelete";
    break;
  case ModuleType::Controller_DataplaneExpireItemsSingleMapIteratively:
    os << "Controller_DataplaneExpireItemsSingleMapIteratively";
    break;
  case ModuleType::Controller_DchainAllocate:
    os << "Controller_DchainAllocate";
    break;
  case ModuleType::Controller_DchainAllocateNewIndex:
    os << "Controller_DchainAllocateNewIndex";
    break;
  case ModuleType::Controller_DchainRejuvenateIndex:
    os << "Controller_DchainRejuvenateIndex";
    break;
  case ModuleType::Controller_DchainIsIndexAllocated:
    os << "Controller_DchainIsIndexAllocated";
    break;
  case ModuleType::Controller_DchainFreeIndex:
    os << "Controller_DchainFreeIndex";
    break;
  case ModuleType::Controller_DataplaneIntegerAllocatorAllocate:
    os << "Controller_DataplaneIntegerAllocatorAllocate";
    break;
  case ModuleType::Controller_DataplaneIntegerAllocatorFreeIndex:
    os << "Controller_DataplaneIntegerAllocatorFreeIndex";
    break;
  case ModuleType::Controller_DataplaneCMSAllocate:
    os << "Controller_DataplaneCMSAllocate";
    break;
  case ModuleType::Controller_DataplaneCMSQuery:
    os << "Controller_DataplaneCMSQuery";
    break;
  case ModuleType::Controller_DataplaneBloomFilterAllocate:
    os << "Controller_DataplaneBloomFilterAllocate";
    break;
  case ModuleType::Controller_DataplaneBloomFilterQuery:
    os << "Controller_DataplaneBloomFilterQuery";
    break;
  case ModuleType::Controller_DataplaneBloomFilterSet:
    os << "Controller_DataplaneBloomFilterSet";
    break;
  case ModuleType::Controller_VectorAllocate:
    os << "Controller_VectorAllocate";
    break;
  case ModuleType::Controller_VectorRead:
    os << "Controller_VectorRead";
    break;
  case ModuleType::Controller_VectorWrite:
    os << "Controller_VectorWrite";
    break;
  case ModuleType::Controller_MapAllocate:
    os << "Controller_MapAllocate";
    break;
  case ModuleType::Controller_MapGet:
    os << "Controller_MapGet";
    break;
  case ModuleType::Controller_MapPut:
    os << "Controller_MapPut";
    break;
  case ModuleType::Controller_MapErase:
    os << "Controller_MapErase";
    break;
  case ModuleType::Controller_ChtAllocate:
    os << "Controller_ChtAllocate";
    break;
  case ModuleType::Controller_ChtFindBackend:
    os << "Controller_ChtFindBackend";
    break;
  case ModuleType::Controller_HashObj:
    os << "Controller_HashObj";
    break;
  case ModuleType::Controller_FindFirstSetBit:
    os << "Controller_FindFirstSetBit";
    break;
  case ModuleType::Controller_CountTrailingZeros:
    os << "Controller_CountTrailingZeros";
    break;
  case ModuleType::Controller_ApproximateSquare:
    os << "Controller_ApproximateSquare";
    break;
  case ModuleType::Controller_Max:
    os << "Controller_Max";
    break;
  case ModuleType::Controller_Min:
    os << "Controller_Min";
    break;
  case ModuleType::Controller_PowerOfTwo:
    os << "Controller_PowerOfTwo";
    break;
  case ModuleType::Controller_ArithmeticOp:
    os << "Controller_ArithmeticOp";
    break;
  case ModuleType::Controller_RotateLeft:
    os << "Controller_RotateLeft";
    break;
  case ModuleType::Controller_Divide:
    os << "Controller_Divide";
    break;
  case ModuleType::Controller_Ln:
    os << "Controller_Ln";
    break;
  case ModuleType::Controller_DataplaneVectorRegisterAllocate:
    os << "Controller_DataplaneVectorRegisterAllocate";
    break;
  case ModuleType::Controller_DataplaneVectorRegisterLookup:
    os << "Controller_DataplaneVectorRegisterLookup";
    break;
  case ModuleType::Controller_DataplaneVectorRegisterUpdate:
    os << "Controller_DataplaneVectorRegisterUpdate";
    break;
  case ModuleType::Controller_DataplaneVectorIncOrSwap:
    os << "Controller_DataplaneVectorIncOrSwap";
    break;
  case ModuleType::Controller_VectorIncOrSwap:
    os << "Controller_VectorIncOrSwap";
    break;
  case ModuleType::Controller_VectorPeriodicClear:
    os << "Controller_VectorPeriodicClear";
    break;
  case ModuleType::Controller_Crc32HasherInit:
    os << "Controller_Crc32HasherInit";
    break;
  case ModuleType::Controller_Crc32HasherHash:
    os << "Controller_Crc32HasherHash";
    break;
  case ModuleType::Controller_TokenBucketAllocate:
    os << "Controller_TokenBucketAllocate";
    break;
  case ModuleType::Controller_TokenBucketIsTracing:
    os << "Controller_TokenBucketIsTracing";
    break;
  case ModuleType::Controller_TokenBucketTrace:
    os << "Controller_TokenBucketTrace";
    break;
  case ModuleType::Controller_TokenBucketUpdateAndCheck:
    os << "Controller_TokenBucketUpdateAndCheck";
    break;
  case ModuleType::Controller_TokenBucketExpire:
    os << "Controller_TokenBucketExpire";
    break;
  case ModuleType::Controller_DataplaneMeterAllocate:
    os << "Controller_DataplaneMeterAllocate";
    break;
  case ModuleType::Controller_DataplaneMeterInsert:
    os << "Controller_DataplaneMeterInsert";
    break;
  case ModuleType::Controller_DataplaneMeterIsTracing:
    os << "Controller_DataplaneMeterIsTracing";
    break;
  case ModuleType::Controller_DataplaneLPMAllocate:
    os << "Controller_DataplaneLPMAllocate";
    break;
  case ModuleType::Controller_DataplaneLPMUpdate:
    os << "Controller_DataplaneLPMUpdate";
    break;
  case ModuleType::Controller_DataplaneLPMLookup:
    os << "Controller_DataplaneLPMLookup";
    break;
  case ModuleType::Controller_LPMAllocate:
    os << "Controller_LPMAllocate";
    break;
  case ModuleType::Controller_LPMUpdate:
    os << "Controller_LPMUpdate";
    break;
  case ModuleType::Controller_LPMLookup:
    os << "Controller_LPMLookup";
    break;
  case ModuleType::Controller_DataplaneCacheTableAllocate:
    os << "Controller_DataplaneCacheTableAllocate";
    break;
  case ModuleType::Controller_DataplaneCacheTableLookup:
    os << "Controller_DataplaneCacheTableLookup";
    break;
  case ModuleType::Controller_DataplaneCacheTablePut:
    os << "Controller_DataplaneCacheTablePut";
    break;
  case ModuleType::Controller_CacheAllocate:
    os << "Controller_CacheAllocate";
    break;
  case ModuleType::Controller_CacheGet:
    os << "Controller_CacheGet";
    break;
  case ModuleType::Controller_CachePut:
    os << "Controller_CachePut";
    break;
  case ModuleType::Controller_DataplaneDecisionTreeAllocate:
    os << "Controller_DataplaneDecisionTreeAllocate";
    break;
  case ModuleType::Controller_DataplaneDecisionTreeFromFile:
    os << "Controller_DataplaneDecisionTreeFromFile";
    break;
  case ModuleType::Controller_DataplaneDecisionTreePredict:
    os << "Controller_DataplaneDecisionTreePredict";
    break;
  case ModuleType::Controller_DecisionTreeAllocate:
    os << "Controller_DecisionTreeAllocate";
    break;
  case ModuleType::Controller_DecisionTreeFromFile:
    os << "Controller_DecisionTreeFromFile";
    break;
  case ModuleType::Controller_DecisionTreePredict:
    os << "Controller_DecisionTreePredict";
    break;
  case ModuleType::Controller_CMSAllocate:
    os << "Controller_CMSAllocate";
    break;
  case ModuleType::Controller_CMSUpdate:
    os << "Controller_CMSUpdate";
    break;
  case ModuleType::Controller_CMSQuery:
    os << "Controller_CMSQuery";
    break;
  case ModuleType::Controller_CMSIncrement:
    os << "Controller_CMSIncrement";
    break;
  case ModuleType::Controller_CMSCountMin:
    os << "Controller_CMSCountMin";
    break;
  case ModuleType::Controller_DataplaneCuckooHashTableAllocate:
    os << "Controller_DataplaneCuckooHashTableAllocate";
    break;
  case ModuleType::Controller_BloomFilterAllocate:
    os << "Controller_BloomFilterAllocate";
    break;
  case ModuleType::Controller_BloomFilterQuery:
    os << "Controller_BloomFilterQuery";
    break;
  case ModuleType::Controller_BloomFilterSet:
    os << "Controller_BloomFilterSet";
    break;
  case ModuleType::x86_Ignore:
    os << "x86_Ignore";
    break;
  case ModuleType::x86_If:
    os << "x86_If";
    break;
  case ModuleType::x86_Then:
    os << "x86_Then";
    break;
  case ModuleType::x86_Else:
    os << "x86_Else";
    break;
  case ModuleType::x86_Forward:
    os << "x86_Forward";
    break;
  case ModuleType::x86_ParseHeader:
    os << "x86_ParseHeader";
    break;
  case ModuleType::x86_ModifyHeader:
    os << "x86_ModifyHeader";
    break;
  case ModuleType::x86_MapGet:
    os << "x86_MapGet";
    break;
  case ModuleType::x86_MapPut:
    os << "x86_MapPut";
    break;
  case ModuleType::x86_MapErase:
    os << "x86_MapErase";
    break;
  case ModuleType::x86_VectorRead:
    os << "x86_VectorRead";
    break;
  case ModuleType::x86_VectorWrite:
    os << "x86_VectorWrite";
    break;
  case ModuleType::x86_DchainAllocateNewIndex:
    os << "x86_DchainAllocateNewIndex";
    break;
  case ModuleType::x86_DchainRejuvenateIndex:
    os << "x86_DchainRejuvenateIndex";
    break;
  case ModuleType::x86_DchainIsIndexAllocated:
    os << "x86_DchainIsIndexAllocated";
    break;
  case ModuleType::x86_DchainFreeIndex:
    os << "x86_DchainFreeIndex";
    break;
  case ModuleType::x86_CMSIncrement:
    os << "x86_CMSIncrement";
    break;
  case ModuleType::x86_CMSCountMin:
    os << "x86_CMSCountMin";
    break;
  case ModuleType::x86_CMSPeriodicCleanup:
    os << "x86_CMSPeriodicCleanup";
    break;
  case ModuleType::x86_Drop:
    os << "x86_Drop";
    break;
  case ModuleType::x86_Broadcast:
    os << "x86_Broadcast";
    break;
  case ModuleType::x86_ExpireItemsSingleMap:
    os << "x86_ExpireItemsSingleMap";
    break;
  case ModuleType::x86_ExpireItemsSingleMapIteratively:
    os << "x86_ExpireItemsSingleMapIteratively";
    break;
  case ModuleType::x86_ChecksumUpdate:
    os << "x86_ChecksumUpdate";
    break;
  case ModuleType::x86_ChtFindBackend:
    os << "x86_ChtFindBackend";
    break;
  case ModuleType::x86_HashObj:
    os << "x86_HashObj";
    break;
  case ModuleType::x86_Crc32HasherHash:
    os << "x86_Crc32HasherHash";
    break;
  case ModuleType::x86_VectorIncOrSwap:
    os << "x86_VectorIncOrSwap";
    break;
  case ModuleType::x86_VectorPeriodicClear:
    os << "x86_VectorPeriodicClear";
    break;
  case ModuleType::x86_TokenBucketIsTracing:
    os << "x86_TokenBucketIsTracing";
    break;
  case ModuleType::x86_TokenBucketTrace:
    os << "x86_TokenBucketTrace";
    break;
  case ModuleType::x86_TokenBucketUpdateAndCheck:
    os << "x86_TokenBucketUpdateAndCheck";
    break;
  case ModuleType::x86_TokenBucketExpire:
    os << "x86_TokenBucketExpire";
    break;
  }

  return os;
}

inline std::string to_string(ModuleType type) {
  std::stringstream ss;
  ss << type;
  return ss.str();
}

class Module {
protected:
  ModuleType type;
  TargetType target;
  TargetType next_target;
  std::string name;
  const BDDNode *node;

  Module(ModuleType _type, TargetType _target, const std::string &_name, const BDDNode *_node)
      : type(_type), target(_target), next_target(_target), name(_name), node(_node) {}

  Module(ModuleType _type, TargetType _target, TargetType _next_target, const std::string &_name, const BDDNode *_node)
      : type(_type), target(_target), next_target(_next_target), name(_name), node(_node) {}

public:
  Module(const Module &other) = delete;
  Module(Module &&other)      = delete;

  Module &operator=(const Module &other) = delete;

  virtual ~Module() {}

  ModuleType get_type() const { return type; }
  const std::string &get_name() const { return name; }
  TargetType get_target() const { return target; }
  TargetType get_next_target() const { return next_target; }
  const BDDNode *get_node() const { return node; }

  void set_node(const BDDNode *new_node) { node = new_node; }

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const = 0;
  virtual Module *clone() const                                                                  = 0;
};

} // namespace LibSynapse
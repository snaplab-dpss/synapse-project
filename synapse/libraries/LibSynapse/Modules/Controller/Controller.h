#pragma once

#include <LibSynapse/Target.h>
#include <LibSynapse/Modules/ModuleFactory.h>
#include <LibSynapse/Modules/Controller/ControllerContext.h>

#include <LibSynapse/Modules/Controller/Ignore.h>
#include <LibSynapse/Modules/Controller/ParseHeader.h>
#include <LibSynapse/Modules/Controller/DnsGetResponse.h>
#include <LibSynapse/Modules/Controller/ModifyHeader.h>
#include <LibSynapse/Modules/Controller/If.h>
#include <LibSynapse/Modules/Controller/Then.h>
#include <LibSynapse/Modules/Controller/Else.h>
#include <LibSynapse/Modules/Controller/Forward.h>
#include <LibSynapse/Modules/Controller/Broadcast.h>
#include <LibSynapse/Modules/Controller/Drop.h>
#include <LibSynapse/Modules/Controller/AbortTransaction.h>
#include <LibSynapse/Modules/Controller/DataplaneMapTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneMapTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneMapTableUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneMapTableDelete.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableInsert.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableDelete.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableGuardCheck.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableDelete.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorTableUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneDchainTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneDchainTableAllocateNewIndex.h>
#include <LibSynapse/Modules/Controller/DataplaneDchainTableFreeIndex.h>
#include <LibSynapse/Modules/Controller/DataplaneDchainTableIsIndexAllocated.h>
#include <LibSynapse/Modules/Controller/DataplaneDchainTableRefreshIndex.h>
#include <LibSynapse/Modules/Controller/DchainAllocate.h>
#include <LibSynapse/Modules/Controller/DchainAllocateNewIndex.h>
#include <LibSynapse/Modules/Controller/DchainIsIndexAllocated.h>
#include <LibSynapse/Modules/Controller/DchainRejuvenateIndex.h>
#include <LibSynapse/Modules/Controller/DchainFreeIndex.h>
#include <LibSynapse/Modules/Controller/VectorAllocate.h>
#include <LibSynapse/Modules/Controller/VectorRead.h>
#include <LibSynapse/Modules/Controller/VectorWrite.h>
#include <LibSynapse/Modules/Controller/MapAllocate.h>
#include <LibSynapse/Modules/Controller/MapGet.h>
#include <LibSynapse/Modules/Controller/MapPut.h>
#include <LibSynapse/Modules/Controller/MapErase.h>
#include <LibSynapse/Modules/Controller/ChecksumUpdate.h>
#include <LibSynapse/Modules/Controller/ChtAllocate.h>
#include <LibSynapse/Modules/Controller/ChtFindBackend.h>
#include <LibSynapse/Modules/Controller/HashObj.h>
#include <LibSynapse/Modules/Controller/FindFirstSetBit.h>
#include <LibSynapse/Modules/Controller/CountTrailingZeros.h>
#include <LibSynapse/Modules/Controller/ApproximateSquare.h>
#include <LibSynapse/Modules/Controller/Max.h>
#include <LibSynapse/Modules/Controller/Min.h>
#include <LibSynapse/Modules/Controller/PowerOfTwo.h>
#include <LibSynapse/Modules/Controller/ArithmeticOp.h>
#include <LibSynapse/Modules/Controller/RotateLeft.h>
#include <LibSynapse/Modules/Controller/Divide.h>
#include <LibSynapse/Modules/Controller/Ln.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorRegisterAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorRegisterLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorRegisterUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorIncOrSwap.h>
#include <LibSynapse/Modules/Controller/VectorIncOrSwap.h>
#include <LibSynapse/Modules/Controller/VectorPeriodicClear.h>
#include <LibSynapse/Modules/Controller/Crc32HasherInit.h>
#include <LibSynapse/Modules/Controller/Crc32HasherHash.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableRead.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableWrite.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableAllocateAndWrite.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableIsIndexAllocated.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedSetAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedSetRead.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedSetWrite.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedSetAllocateAndWrite.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableRead.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableIsIndexAllocated.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableDelete.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableOutOfBandUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneCMSAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneCMSQuery.h>
#include <LibSynapse/Modules/Controller/DataplaneBloomFilterAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneBloomFilterQuery.h>
#include <LibSynapse/Modules/Controller/DataplaneBloomFilterSet.h>
#include <LibSynapse/Modules/Controller/TokenBucketAllocate.h>
#include <LibSynapse/Modules/Controller/TokenBucketIsTracing.h>
#include <LibSynapse/Modules/Controller/TokenBucketTrace.h>
#include <LibSynapse/Modules/Controller/TokenBucketUpdateAndCheck.h>
#include <LibSynapse/Modules/Controller/TokenBucketExpire.h>
#include <LibSynapse/Modules/Controller/DataplaneMeterAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneMeterInsert.h>
#include <LibSynapse/Modules/Controller/DataplaneMeterIsTracing.h>
#include <LibSynapse/Modules/Controller/DataplaneLPMAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneLPMUpdate.h>
#include <LibSynapse/Modules/Controller/DataplaneLPMLookup.h>
#include <LibSynapse/Modules/Controller/LPMAllocate.h>
#include <LibSynapse/Modules/Controller/LPMUpdate.h>
#include <LibSynapse/Modules/Controller/LPMLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneCacheTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneCacheTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneCacheTablePut.h>
#include <LibSynapse/Modules/Controller/CacheAllocate.h>
#include <LibSynapse/Modules/Controller/CacheGet.h>
#include <LibSynapse/Modules/Controller/CachePut.h>
#include <LibSynapse/Modules/Controller/DataplaneDecisionTreeAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneDecisionTreeFromFile.h>
#include <LibSynapse/Modules/Controller/DataplaneDecisionTreePredict.h>
#include <LibSynapse/Modules/Controller/DecisionTreeAllocate.h>
#include <LibSynapse/Modules/Controller/DecisionTreeFromFile.h>
#include <LibSynapse/Modules/Controller/DecisionTreePredict.h>
#include <LibSynapse/Modules/Controller/DataplaneIntegerAllocatorAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneIntegerAllocatorFreeIndex.h>
#include <LibSynapse/Modules/Controller/CMSAllocate.h>
#include <LibSynapse/Modules/Controller/CMSUpdate.h>
#include <LibSynapse/Modules/Controller/CMSQuery.h>
#include <LibSynapse/Modules/Controller/CMSIncrement.h>
#include <LibSynapse/Modules/Controller/CMSCountMin.h>
#include <LibSynapse/Modules/Controller/BloomFilterAllocate.h>
#include <LibSynapse/Modules/Controller/BloomFilterQuery.h>
#include <LibSynapse/Modules/Controller/BloomFilterSet.h>
#include <LibSynapse/Modules/Controller/DataplaneCuckooHashTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneExpireItemsSingleMapIteratively.h>

namespace LibSynapse {
namespace Controller {

struct ControllerTarget : public Target {
  ControllerTarget()
      : Target(
            TargetType::Controller,
            []() -> std::vector<std::unique_ptr<ModuleFactory>> {
              std::vector<std::unique_ptr<ModuleFactory>> f;
              f.push_back(std::make_unique<IgnoreFactory>());
              f.push_back(std::make_unique<ParseHeaderFactory>());
              f.push_back(std::make_unique<DnsGetResponseFactory>());
              f.push_back(std::make_unique<ModifyHeaderFactory>());
              f.push_back(std::make_unique<ChecksumUpdateFactory>());
              f.push_back(std::make_unique<IfFactory>());
              f.push_back(std::make_unique<ThenFactory>());
              f.push_back(std::make_unique<ElseFactory>());
              f.push_back(std::make_unique<ForwardFactory>());
              f.push_back(std::make_unique<BroadcastFactory>());
              f.push_back(std::make_unique<DropFactory>());
              f.push_back(std::make_unique<AbortTransactionFactory>());
              f.push_back(std::make_unique<DataplaneMapTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneMapTableLookupFactory>());
              f.push_back(std::make_unique<DataplaneMapTableUpdateFactory>());
              f.push_back(std::make_unique<DataplaneMapTableDeleteFactory>());
              f.push_back(std::make_unique<DataplaneMapSetTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneMapSetTableLookupFactory>());
              f.push_back(std::make_unique<DataplaneMapSetTableUpdateFactory>());
              f.push_back(std::make_unique<DataplaneMapSetTableInsertFactory>());
              f.push_back(std::make_unique<DataplaneMapSetTableDeleteFactory>());
              f.push_back(std::make_unique<DataplaneGuardedMapTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneGuardedMapTableLookupFactory>());
              f.push_back(std::make_unique<DataplaneGuardedMapTableGuardCheckFactory>());
              f.push_back(std::make_unique<DataplaneGuardedMapTableUpdateFactory>());
              f.push_back(std::make_unique<DataplaneGuardedMapTableDeleteFactory>());
              f.push_back(std::make_unique<DataplaneVectorTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneVectorTableLookupFactory>());
              f.push_back(std::make_unique<DataplaneVectorTableUpdateFactory>());
              f.push_back(std::make_unique<DataplaneDchainTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneDchainTableAllocateNewIndexFactory>());
              f.push_back(std::make_unique<DataplaneDchainTableFreeIndexFactory>());
              f.push_back(std::make_unique<DataplaneDchainTableIsIndexAllocatedFactory>());
              f.push_back(std::make_unique<DataplaneDchainTableRefreshIndexFactory>());
              f.push_back(std::make_unique<DchainAllocateFactory>());
              f.push_back(std::make_unique<DchainAllocateNewIndexFactory>());
              f.push_back(std::make_unique<DchainIsIndexAllocatedFactory>());
              f.push_back(std::make_unique<DchainRejuvenateIndexFactory>());
              f.push_back(std::make_unique<DchainFreeIndexFactory>());
              f.push_back(std::make_unique<VectorAllocateFactory>());
              f.push_back(std::make_unique<VectorReadFactory>());
              f.push_back(std::make_unique<VectorWriteFactory>());
              f.push_back(std::make_unique<MapAllocateFactory>());
              f.push_back(std::make_unique<MapGetFactory>());
              f.push_back(std::make_unique<MapPutFactory>());
              f.push_back(std::make_unique<MapEraseFactory>());
              f.push_back(std::make_unique<ChtAllocateFactory>());
              f.push_back(std::make_unique<ChtFindBackendFactory>());
              f.push_back(std::make_unique<HashObjFactory>());
              f.push_back(std::make_unique<FindFirstSetBitFactory>());
              f.push_back(std::make_unique<CountTrailingZerosFactory>());
              f.push_back(std::make_unique<ApproximateSquareFactory>());
              f.push_back(std::make_unique<MaxFactory>());
              f.push_back(std::make_unique<MinFactory>());
              f.push_back(std::make_unique<PowerOfTwoFactory>());
              f.push_back(std::make_unique<DivideFactory>());
              f.push_back(std::make_unique<LnFactory>());
              f.push_back(std::make_unique<ArithmeticOpFactory>());
              f.push_back(std::make_unique<RotateLeftFactory>());
              f.push_back(std::make_unique<DataplaneVectorRegisterAllocateFactory>());
              f.push_back(std::make_unique<DataplaneVectorRegisterLookupFactory>());
              f.push_back(std::make_unique<DataplaneVectorRegisterUpdateFactory>());
              f.push_back(std::make_unique<DataplaneVectorIncOrSwapFactory>());
              f.push_back(std::make_unique<VectorIncOrSwapFactory>());
              f.push_back(std::make_unique<VectorPeriodicClearFactory>());
              f.push_back(std::make_unique<Crc32HasherInitFactory>());
              f.push_back(std::make_unique<Crc32HasherHashFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedTableReadFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedTableWriteFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedTableAllocateAndWriteFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedTableIsIndexAllocatedFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedSetAllocateFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedSetReadFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedSetWriteFactory>());
              f.push_back(std::make_unique<DataplaneFCFSCachedSetAllocateAndWriteFactory>());
              f.push_back(std::make_unique<DataplaneHHTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneHHTableReadFactory>());
              f.push_back(std::make_unique<DataplaneHHTableUpdateFactory>());
              f.push_back(std::make_unique<DataplaneHHTableIsIndexAllocatedFactory>());
              f.push_back(std::make_unique<DataplaneHHTableDeleteFactory>());
              f.push_back(std::make_unique<DataplaneHHTableOutOfBandUpdateFactory>());
              f.push_back(std::make_unique<DataplaneCMSAllocateFactory>());
              f.push_back(std::make_unique<DataplaneCMSQueryFactory>());
              f.push_back(std::make_unique<DataplaneBloomFilterAllocateFactory>());
              f.push_back(std::make_unique<DataplaneBloomFilterQueryFactory>());
              f.push_back(std::make_unique<DataplaneBloomFilterSetFactory>());
              f.push_back(std::make_unique<TokenBucketAllocateFactory>());
              f.push_back(std::make_unique<TokenBucketIsTracingFactory>());
              f.push_back(std::make_unique<TokenBucketTraceFactory>());
              f.push_back(std::make_unique<TokenBucketUpdateAndCheckFactory>());
              f.push_back(std::make_unique<TokenBucketExpireFactory>());
              f.push_back(std::make_unique<DataplaneMeterAllocateFactory>());
              f.push_back(std::make_unique<DataplaneMeterInsertFactory>());
              f.push_back(std::make_unique<DataplaneLPMAllocateFactory>());
              f.push_back(std::make_unique<DataplaneLPMUpdateFactory>());
              f.push_back(std::make_unique<DataplaneLPMLookupFactory>());
              f.push_back(std::make_unique<LPMAllocateFactory>());
              f.push_back(std::make_unique<LPMUpdateFactory>());
              f.push_back(std::make_unique<LPMLookupFactory>());
              f.push_back(std::make_unique<DataplaneCacheTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneCacheTableLookupFactory>());
              f.push_back(std::make_unique<DataplaneCacheTablePutFactory>());
              f.push_back(std::make_unique<CacheAllocateFactory>());
              f.push_back(std::make_unique<CacheGetFactory>());
              f.push_back(std::make_unique<CachePutFactory>());
              f.push_back(std::make_unique<DataplaneDecisionTreeAllocateFactory>());
              f.push_back(std::make_unique<DataplaneDecisionTreeFromFileFactory>());
              f.push_back(std::make_unique<DataplaneDecisionTreePredictFactory>());
              f.push_back(std::make_unique<DecisionTreeAllocateFactory>());
              f.push_back(std::make_unique<DecisionTreeFromFileFactory>());
              f.push_back(std::make_unique<DecisionTreePredictFactory>());
              f.push_back(std::make_unique<DataplaneIntegerAllocatorAllocateFactory>());
              f.push_back(std::make_unique<DataplaneIntegerAllocatorFreeIndexFactory>());
              f.push_back(std::make_unique<CMSAllocateFactory>());
              f.push_back(std::make_unique<CMSUpdateFactory>());
              f.push_back(std::make_unique<CMSQueryFactory>());
              f.push_back(std::make_unique<CMSIncrementFactory>());
              f.push_back(std::make_unique<CMSCountMinFactory>());
              f.push_back(std::make_unique<BloomFilterAllocateFactory>());
              f.push_back(std::make_unique<BloomFilterQueryFactory>());
              f.push_back(std::make_unique<BloomFilterSetFactory>());
              f.push_back(std::make_unique<DataplaneCuckooHashTableAllocateFactory>());
              f.push_back(std::make_unique<DataplaneExpireItemsSingleMapIterativelyFactory>());
              return f;
            }(),
            std::make_unique<ControllerContext>()) {}
};

} // namespace Controller
} // namespace LibSynapse
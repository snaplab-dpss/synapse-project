#pragma once

#include <memory>

namespace LibSynapse {

class EP;
class EPNode;

namespace Tofino {
class SendToController;
class Recirculate;
class SendToEgress;
class Ignore;
class If;
class Then;
class Else;
class Forward;
class Drop;
class Broadcast;
class ParserExtraction;
class ParserCondition;
class ParserReject;
class ModifyHeader;
class ChecksumUpdate;
class MapTableLookup;
class MapSetTableLookup;
class GuardedMapTableLookup;
class GuardedMapTableGuardCheck;
class DchainTableLookup;
class VectorTableLookup;
class VectorRegisterLookup;
class VectorRegisterUpdate;
class VectorRegisterModify;
class VectorRegisterReadConditionalUpdate;
class VectorRegisterReadConditionalUpdateSingleAction;
class VectorRegisterReadConditionalIncrement;
class FCFSCachedTableRead;
class FCFSCachedTableReadInsert;
class FCFSCachedTableInsert;
class FCFSCachedTableIsIndexAllocated;
class FCFSCachedSetRead;
class FCFSCachedSetReadInsert;
class FCFSCachedSetInsert;
class MeterUpdate;
class HHTableRead;
class HHTableOutOfBandUpdate;
class IntegerAllocatorRejuvenate;
class IntegerAllocatorAllocate;
class IntegerAllocatorIsAllocated;
class CMSQuery;
class CMSIncrement;
class CMSIncAndQuery;
class BloomFilterQuery;
class BloomFilterSet;
class BloomFilterQueryAndSet;
class LPMLookup;
class CacheTableLookup;
class CacheTablePut;
class DecisionTreePredict;
class DnsGetResponse;
class CuckooHashTableReadWrite;
class HashObj;
class Crc32HasherHash;
class VectorIncOrSwap;
class CountTrailingZeros;
class ApproximateSquare;
class MinMax;
class FindFirstSetBit;
class PowerOfTwo;
class Ln;
class Divide;
class ArithmeticOp;
class RotateLeft;
class RotateLeftShifts;
} // namespace Tofino

namespace Controller {
class Ignore;
class ParseHeader;
class DnsGetResponse;
class ModifyHeader;
class ChecksumUpdate;
class If;
class Then;
class Else;
class Forward;
class Broadcast;
class Drop;
class AbortTransaction;

class DataplaneMapTableAllocate;
class DataplaneMapTableLookup;
class DataplaneMapTableUpdate;
class DataplaneMapTableDelete;
class DataplaneMapSetTableAllocate;
class DataplaneMapSetTableLookup;
class DataplaneMapSetTableUpdate;
class DataplaneMapSetTableInsert;
class DataplaneMapSetTableDelete;
class DataplaneGuardedMapTableAllocate;
class DataplaneGuardedMapTableLookup;
class DataplaneGuardedMapTableGuardCheck;
class GuardedMapTableGuardCheck;
class DataplaneGuardedMapTableUpdate;
class DataplaneGuardedMapTableDelete;
class DataplaneVectorTableAllocate;
class DataplaneVectorTableLookup;
class DataplaneVectorTableUpdate;
class DataplaneDchainTableAllocate;
class DataplaneDchainTableIsIndexAllocated;
class DataplaneDchainTableAllocateNewIndex;
class DataplaneDchainTableFreeIndex;
class DataplaneDchainTableRefreshIndex;
class DataplaneVectorRegisterAllocate;
class DataplaneVectorRegisterLookup;
class DataplaneVectorRegisterUpdate;
class DataplaneVectorIncOrSwap;
class VectorIncOrSwap;
class VectorPeriodicClear;
class Crc32HasherInit;
class Crc32HasherHash;
class DataplaneFCFSCachedTableAllocate;
class DataplaneFCFSCachedTableRead;
class DataplaneFCFSCachedTableWrite;
class DataplaneFCFSCachedTableAllocateAndWrite;
class DataplaneFCFSCachedTableIsIndexAllocated;
class DataplaneFCFSCachedSetAllocate;
class DataplaneFCFSCachedSetRead;
class DataplaneFCFSCachedSetWrite;
class DataplaneFCFSCachedSetAllocateAndWrite;
class DataplaneHHTableAllocate;
class DataplaneHHTableRead;
class DataplaneHHTableUpdate;
class DataplaneHHTableDelete;
class DataplaneHHTableIsIndexAllocated;
class DataplaneHHTableOutOfBandUpdate;
class DataplaneMeterAllocate;
class DataplaneMeterInsert;
class DataplaneMeterIsTracing;
class DataplaneLPMAllocate;
class DataplaneLPMUpdate;
class DataplaneLPMLookup;
class LPMAllocate;
class LPMUpdate;
class LPMLookup;
class DataplaneCacheTableAllocate;
class DataplaneCacheTableLookup;
class DataplaneCacheTablePut;
class CacheAllocate;
class CacheGet;
class CachePut;
class DataplaneDecisionTreeAllocate;
class DataplaneDecisionTreeFromFile;
class DataplaneDecisionTreePredict;
class DecisionTreeAllocate;
class DecisionTreeFromFile;
class DecisionTreePredict;
class DataplaneIntegerAllocatorAllocate;
class DataplaneIntegerAllocatorFreeIndex;
class DataplaneCMSAllocate;
class DataplaneCMSQuery;
class DataplaneCuckooHashTableAllocate;
class DataplaneExpireItemsSingleMapIteratively;
class DataplaneBloomFilterAllocate;
class DataplaneBloomFilterQuery;
class DataplaneBloomFilterSet;

class DchainAllocate;
class DchainAllocateNewIndex;
class DchainRejuvenateIndex;
class DchainIsIndexAllocated;
class DchainFreeIndex;
class VectorAllocate;
class VectorRead;
class VectorWrite;
class MapAllocate;
class MapGet;
class MapPut;
class MapErase;
class ChtAllocate;
class ChtFindBackend;
class HashObj;
class FindFirstSetBit;
class CountTrailingZeros;
class ApproximateSquare;
class Max;
class Min;
class PowerOfTwo;
class Divide;
class Ln;
class ArithmeticOp;
class RotateLeft;
class TokenBucketAllocate;
class TokenBucketIsTracing;
class TokenBucketTrace;
class TokenBucketUpdateAndCheck;
class TokenBucketExpire;
class CMSAllocate;
class CMSUpdate;
class CMSQuery;
class CMSIncrement;
class CMSCountMin;
class BloomFilterAllocate;
class BloomFilterQuery;
class BloomFilterSet;
} // namespace Controller

namespace x86 {
class Ignore;
class ParseHeader;
class ModifyHeader;
class If;
class Then;
class Else;
class Forward;
class Broadcast;
class Drop;
class MapGet;
class MapPut;
class MapErase;
class ExpireItemsSingleMap;
class ExpireItemsSingleMapIteratively;
class VectorRead;
class VectorWrite;
class ChecksumUpdate;
class DchainAllocateNewIndex;
class DchainRejuvenateIndex;
class DchainIsIndexAllocated;
class DchainFreeIndex;
class CMSIncrement;
class CMSCountMin;
class CMSPeriodicCleanup;
class ChtFindBackend;
class HashObj;
class Crc32HasherHash;
class VectorIncOrSwap;
class VectorPeriodicClear;
class TokenBucketIsTracing;
class TokenBucketTrace;
class TokenBucketUpdateAndCheck;
class TokenBucketExpire;
} // namespace x86

class EPVisitor {
public:
  EPVisitor()                  = default;
  EPVisitor(const EPVisitor &) = default;
  EPVisitor(EPVisitor &&)      = default;
  virtual ~EPVisitor()         = default;

  enum class Action { skipChildren, doChildren };

  virtual void visit(const EP *);
  virtual void visit(const EP *, const EPNode *);
  virtual void visit_children(const EP *, const EPNode *);

  // ========================================
  // Tofino
  // ========================================

  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToController *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Recirculate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToEgress *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Ignore *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::If *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Then *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Else *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Forward *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Drop *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Broadcast *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ParserExtraction *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ParserCondition *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ParserReject *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ModifyHeader *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ChecksumUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::MapTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::MapSetTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::GuardedMapTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::GuardedMapTableGuardCheck *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::DchainTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterModify *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterReadConditionalUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterReadConditionalUpdateSingleAction *m) {
    return Action::doChildren;
  }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterReadConditionalIncrement *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableReadInsert *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableInsert *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableIsIndexAllocated *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedSetRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedSetReadInsert *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedSetInsert *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::MeterUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::HHTableRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::HHTableOutOfBandUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::IntegerAllocatorRejuvenate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::IntegerAllocatorAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::IntegerAllocatorIsAllocated *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CMSQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CMSIncrement *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CMSIncAndQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::BloomFilterQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::BloomFilterSet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::BloomFilterQueryAndSet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::LPMLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CacheTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CacheTablePut *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::DecisionTreePredict *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::DnsGetResponse *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CuckooHashTableReadWrite *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::HashObj *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Crc32HasherHash *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorIncOrSwap *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::CountTrailingZeros *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ApproximateSquare *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::MinMax *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::FindFirstSetBit *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::PowerOfTwo *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Ln *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::Divide *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::ArithmeticOp *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::RotateLeft *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Tofino::RotateLeftShifts *m) { return Action::doChildren; }

  // ========================================
  // Controller
  // ========================================

  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Ignore *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ParseHeader *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DnsGetResponse *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ModifyHeader *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ChecksumUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::If *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Then *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Else *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Forward *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Broadcast *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Drop *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::AbortTransaction *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableDelete *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableInsert *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableDelete *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableGuardCheck *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableDelete *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableIsIndexAllocated *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableAllocateNewIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableFreeIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableRefreshIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainAllocateNewIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainRejuvenateIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainIsIndexAllocated *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainFreeIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorWrite *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapGet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapPut *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapErase *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ChtAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ChtFindBackend *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::HashObj *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::FindFirstSetBit *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CountTrailingZeros *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ApproximateSquare *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Max *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Min *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::PowerOfTwo *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Divide *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Ln *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::ArithmeticOp *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::RotateLeft *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorIncOrSwap *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorIncOrSwap *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorPeriodicClear *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Crc32HasherInit *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::Crc32HasherHash *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableWrite *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableAllocateAndWrite *m) {
    return Action::doChildren;
  }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableIsIndexAllocated *m) {
    return Action::doChildren;
  }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetWrite *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetAllocateAndWrite *m) {
    return Action::doChildren;
  }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableIsIndexAllocated *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableOutOfBandUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableDelete *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketIsTracing *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketTrace *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketUpdateAndCheck *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketExpire *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterInsert *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterIsTracing *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::LPMAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::LPMUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::LPMLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTableLookup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTablePut *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CacheAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CacheGet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CachePut *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreeAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreeFromFile *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreePredict *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreeAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreeFromFile *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreePredict *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneIntegerAllocatorAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneIntegerAllocatorFreeIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCMSAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCMSQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterSet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSIncrement *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSCountMin *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterQuery *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterSet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCuckooHashTableAllocate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneExpireItemsSingleMapIteratively *m) {
    return Action::doChildren;
  }

  // ========================================
  // x86
  // ========================================

  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Ignore *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::If *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Then *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Else *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Forward *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Broadcast *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Drop *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::ParseHeader *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::ModifyHeader *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::MapGet *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::ExpireItemsSingleMap *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::ExpireItemsSingleMapIteratively *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::DchainRejuvenateIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::VectorRead *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::VectorWrite *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::DchainAllocateNewIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::MapPut *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::ChecksumUpdate *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::DchainIsIndexAllocated *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::CMSIncrement *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::CMSCountMin *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::CMSPeriodicCleanup *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::MapErase *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::DchainFreeIndex *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::ChtFindBackend *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::HashObj *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::Crc32HasherHash *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::VectorIncOrSwap *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::VectorPeriodicClear *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::TokenBucketIsTracing *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::TokenBucketTrace *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::TokenBucketUpdateAndCheck *m) { return Action::doChildren; }
  virtual Action visit(const EP *ep, const EPNode *ep_node, const x86::TokenBucketExpire *m) { return Action::doChildren; }

protected:
  virtual void log(const EPNode *) const;
};

} // namespace LibSynapse
#include <LibSynapse/Visualizers/EPVisualizer.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Modules/Controller/Controller.h>

#include <ctime>
#include <fstream>
#include <limits>
#include <cmath>
#include <unistd.h>

#define SHOW_MODULE_NAME(M)                                                                                                                          \
  EPVisitor::Action EPViz::visit(const EP *ep, const EPNode *ep_node, const M *node) {                                                               \
    function_call(ep_node, node->get_node(), node->get_target(), node->get_name());                                                                  \
    return EPVisitor::Action::doChildren;                                                                                                            \
  }

#define VISIT_BRANCH(M)                                                                                                                              \
  EPVisitor::Action EPViz::visit(const EP *ep, const EPNode *ep_node, const M *node) {                                                               \
    branch(ep_node, node->get_node(), node->get_target(), node->get_name());                                                                         \
    return EPVisitor::Action::doChildren;                                                                                                            \
  }

#define IGNORE_MODULE(M)                                                                                                                             \
  EPVisitor::Action EPViz::visit(const EP *ep, const EPNode *ep_node, const M *node) { return EPVisitor::Action::doChildren; }

namespace LibSynapse {

using LibCore::pretty_print_expr;

IGNORE_MODULE(Controller::Ignore)

EPVisitor::Action EPViz::visit(const EP *ep, const EPNode *ep_node, const Controller::If *node) {
  std::stringstream label_builder;

  label_builder << "\\n";
  label_builder << pretty_print_expr(node->get_condition());

  branch(ep_node, node->get_node(), node->get_target(), label_builder.str());

  return EPVisitor::Action::doChildren;
}

SHOW_MODULE_NAME(Controller::ParseHeader)
SHOW_MODULE_NAME(Controller::DnsGetResponse)
SHOW_MODULE_NAME(Controller::ModifyHeader)
SHOW_MODULE_NAME(Controller::ChecksumUpdate)
SHOW_MODULE_NAME(Controller::Then)
SHOW_MODULE_NAME(Controller::Else)
SHOW_MODULE_NAME(Controller::Forward)
SHOW_MODULE_NAME(Controller::Broadcast)
SHOW_MODULE_NAME(Controller::Drop)
SHOW_MODULE_NAME(Controller::AbortTransaction)
SHOW_MODULE_NAME(Controller::DataplaneMapTableLookup)
SHOW_MODULE_NAME(Controller::DataplaneMapTableUpdate)
SHOW_MODULE_NAME(Controller::DataplaneMapTableDelete)
SHOW_MODULE_NAME(Controller::DataplaneMapSetTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneMapSetTableLookup)
SHOW_MODULE_NAME(Controller::DataplaneMapSetTableUpdate)
SHOW_MODULE_NAME(Controller::DataplaneMapSetTableInsert)
SHOW_MODULE_NAME(Controller::DataplaneMapSetTableDelete)
SHOW_MODULE_NAME(Controller::DataplaneGuardedMapTableLookup)
SHOW_MODULE_NAME(Controller::DataplaneGuardedMapTableGuardCheck)
SHOW_MODULE_NAME(Controller::DataplaneGuardedMapTableUpdate)
SHOW_MODULE_NAME(Controller::DataplaneGuardedMapTableDelete)
SHOW_MODULE_NAME(Controller::DataplaneVectorTableLookup)
SHOW_MODULE_NAME(Controller::DataplaneVectorTableUpdate)
SHOW_MODULE_NAME(Controller::DataplaneDchainTableAllocateNewIndex)
SHOW_MODULE_NAME(Controller::DataplaneDchainTableFreeIndex)
SHOW_MODULE_NAME(Controller::DataplaneDchainTableIsIndexAllocated)
SHOW_MODULE_NAME(Controller::DataplaneDchainTableRefreshIndex)
SHOW_MODULE_NAME(Controller::DchainAllocateNewIndex)
SHOW_MODULE_NAME(Controller::DchainRejuvenateIndex)
SHOW_MODULE_NAME(Controller::DchainIsIndexAllocated)
SHOW_MODULE_NAME(Controller::DchainFreeIndex)
SHOW_MODULE_NAME(Controller::VectorAllocate)
SHOW_MODULE_NAME(Controller::VectorRead)
SHOW_MODULE_NAME(Controller::VectorWrite)
SHOW_MODULE_NAME(Controller::MapGet)
SHOW_MODULE_NAME(Controller::MapPut)
SHOW_MODULE_NAME(Controller::MapErase)
SHOW_MODULE_NAME(Controller::ChtFindBackend)
SHOW_MODULE_NAME(Controller::HashObj)
SHOW_MODULE_NAME(Controller::FindFirstSetBit)
SHOW_MODULE_NAME(Controller::CountTrailingZeros)
SHOW_MODULE_NAME(Controller::ApproximateSquare)
SHOW_MODULE_NAME(Controller::Max)
SHOW_MODULE_NAME(Controller::Min)
SHOW_MODULE_NAME(Controller::PowerOfTwo)
SHOW_MODULE_NAME(Controller::Divide)
SHOW_MODULE_NAME(Controller::Ln)
SHOW_MODULE_NAME(Controller::ArithmeticOp)
SHOW_MODULE_NAME(Controller::RotateLeft)
SHOW_MODULE_NAME(Controller::DataplaneVectorRegisterLookup)
SHOW_MODULE_NAME(Controller::DataplaneVectorRegisterUpdate)
SHOW_MODULE_NAME(Controller::DataplaneVectorIncOrSwap)
SHOW_MODULE_NAME(Controller::VectorIncOrSwap)
SHOW_MODULE_NAME(Controller::VectorPeriodicClear)
SHOW_MODULE_NAME(Controller::Crc32HasherInit)
SHOW_MODULE_NAME(Controller::Crc32HasherHash)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedTableRead)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedTableWrite)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedTableAllocateAndWrite)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedTableIsIndexAllocated)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedSetRead)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedSetWrite)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedSetAllocateAndWrite)
SHOW_MODULE_NAME(Controller::DataplaneHHTableRead)
SHOW_MODULE_NAME(Controller::DataplaneHHTableUpdate)
SHOW_MODULE_NAME(Controller::DataplaneHHTableIsIndexAllocated)
SHOW_MODULE_NAME(Controller::DataplaneHHTableDelete)
SHOW_MODULE_NAME(Controller::DataplaneHHTableOutOfBandUpdate)
SHOW_MODULE_NAME(Controller::TokenBucketIsTracing)
SHOW_MODULE_NAME(Controller::TokenBucketTrace)
SHOW_MODULE_NAME(Controller::TokenBucketUpdateAndCheck)
SHOW_MODULE_NAME(Controller::TokenBucketExpire)
SHOW_MODULE_NAME(Controller::DataplaneMeterInsert)
SHOW_MODULE_NAME(Controller::DataplaneMeterIsTracing)
SHOW_MODULE_NAME(Controller::DataplaneLPMUpdate)
SHOW_MODULE_NAME(Controller::DataplaneLPMLookup)
SHOW_MODULE_NAME(Controller::LPMAllocate)
SHOW_MODULE_NAME(Controller::LPMUpdate)
SHOW_MODULE_NAME(Controller::LPMLookup)
SHOW_MODULE_NAME(Controller::DataplaneCacheTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneCacheTableLookup)
SHOW_MODULE_NAME(Controller::DataplaneCacheTablePut)
SHOW_MODULE_NAME(Controller::CacheAllocate)
SHOW_MODULE_NAME(Controller::CacheGet)
SHOW_MODULE_NAME(Controller::CachePut)
SHOW_MODULE_NAME(Controller::DataplaneDecisionTreeAllocate)
SHOW_MODULE_NAME(Controller::DataplaneDecisionTreeFromFile)
SHOW_MODULE_NAME(Controller::DataplaneDecisionTreePredict)
SHOW_MODULE_NAME(Controller::DecisionTreeAllocate)
SHOW_MODULE_NAME(Controller::DecisionTreeFromFile)
SHOW_MODULE_NAME(Controller::DecisionTreePredict)
SHOW_MODULE_NAME(Controller::DataplaneIntegerAllocatorFreeIndex)
SHOW_MODULE_NAME(Controller::CMSUpdate)
SHOW_MODULE_NAME(Controller::CMSQuery)
SHOW_MODULE_NAME(Controller::CMSIncrement)
SHOW_MODULE_NAME(Controller::CMSCountMin)
SHOW_MODULE_NAME(Controller::BloomFilterSet)
SHOW_MODULE_NAME(Controller::BloomFilterQuery)
SHOW_MODULE_NAME(Controller::DataplaneCMSAllocate)
SHOW_MODULE_NAME(Controller::DataplaneCMSQuery)
SHOW_MODULE_NAME(Controller::DataplaneBloomFilterAllocate)
SHOW_MODULE_NAME(Controller::DataplaneBloomFilterQuery)
SHOW_MODULE_NAME(Controller::DataplaneBloomFilterSet)
SHOW_MODULE_NAME(Controller::DataplaneExpireItemsSingleMapIteratively)

SHOW_MODULE_NAME(Controller::MapAllocate)
SHOW_MODULE_NAME(Controller::DchainAllocate)
SHOW_MODULE_NAME(Controller::ChtAllocate)
SHOW_MODULE_NAME(Controller::CMSAllocate)
SHOW_MODULE_NAME(Controller::BloomFilterAllocate)
SHOW_MODULE_NAME(Controller::TokenBucketAllocate)
SHOW_MODULE_NAME(Controller::DataplaneMapTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneGuardedMapTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneDchainTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneVectorTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneVectorRegisterAllocate)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneFCFSCachedSetAllocate)
SHOW_MODULE_NAME(Controller::DataplaneHHTableAllocate)
SHOW_MODULE_NAME(Controller::DataplaneIntegerAllocatorAllocate)
SHOW_MODULE_NAME(Controller::DataplaneMeterAllocate)
SHOW_MODULE_NAME(Controller::DataplaneLPMAllocate)
SHOW_MODULE_NAME(Controller::DataplaneCuckooHashTableAllocate)

} // namespace LibSynapse

#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

namespace LibSynapse {
namespace Tofino {

class SendToController : public TofinoModule {
private:
  Symbols symbols;
  // A cached structure's punt gate keeps most packets waiting on the same install from the
  // controller. Such a packet leaves through this device when that is what the rest of the NF
  // does with it whatever the controller computes. Null when its fate needs the controller: it is
  // then dropped.
  klee::ref<klee::Expr> gated_dst_device;

public:
  SendToController(const BDDNode *_node, Symbols _symbols, klee::ref<klee::Expr> _gated_dst_device)
      : TofinoModule(ModuleType::Tofino_SendToController, TargetType::Controller, "SendToController", _node), symbols(_symbols),
        gated_dst_device(_gated_dst_device) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const {
    SendToController *cloned = new SendToController(node, symbols, gated_dst_device);
    return cloned;
  }

  const Symbols &get_symbols() const { return symbols; }
  klee::ref<klee::Expr> get_gated_dst_device() const { return gated_dst_device; }

  // Dummy BDD node function to force a SendToController module creation.
  static std::string force_send_to_controller_bdd_node_function_name() { return "tofino_force_send_to_controller"; }
};

class SendToControllerFactory : public TofinoModuleFactory {
public:
  SendToControllerFactory() : TofinoModuleFactory(ModuleType::Tofino_SendToController, "SendToController") {}

  // The device the NF forwards the packet to from `rest` on, when the data plane can do so without
  // the controller: every path forwards it there, the device comes from what the data plane holds at
  // the hand-off, and every header goes back as it was borrowed. Null otherwise.
  static klee::ref<klee::Expr> get_forwarding_without_controller(const EP *ep, const BDDNode *rest, const Symbols &dataplane_symbols);

  // Whether a punt gate at `punt`, before the NF's `rest`, forwards the packets it refuses, as far
  // as speculation can tell from what the data plane holds there.
  static bool is_waiting_traffic_forwarded(const EP *ep, const BDDNode *punt, const BDDNode *rest);
  static bool is_forced_hand_off(const BDDNode *node);
  // The hand-off at `node`, before the NF's `rest`, as the controller writes the switch's state from it;
  // nothing when it writes none.
  static std::optional<controller_state_updates_t> get_controller_state_updates(const Context &ctx, const BDDNode *rest, hit_rate_t hr);

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse
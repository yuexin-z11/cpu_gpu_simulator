#include "socsim/branch_predictor.hpp"

namespace socsim {

bool is_control(Op op) {
    return op == Op::jal || op == Op::jalr || is_conditional(op);
}

bool is_conditional(Op op) {
    switch (op) {
    case Op::beq:
    case Op::bne:
    case Op::blt:
    case Op::bge:
    case Op::bltu:
    case Op::bgeu: return true;
    default: return false;
    }
}

BranchPredictor::BranchPredictor(Predictor kind, std::uint32_t entries)
    : kind_(kind), counters_(entries), targets_(entries) {
    reset();
}

void BranchPredictor::reset() {
    // weakly not taken, so one taken branch is enough to flip it
    for (std::uint8_t& c : counters_)
        c = 1;
    for (Target& t : targets_)
        t = Target{};
}

std::uint32_t BranchPredictor::index(Addr pc) const {
    // instructions are 4 B apart, so drop the two always-zero bits
    return (pc >> 2) & static_cast<std::uint32_t>(counters_.size() - 1);
}

std::optional<Addr> BranchPredictor::predict(Addr pc, Op op) const {
    if (kind_ == Predictor::none) return std::nullopt;
    const Addr fall_through = pc + 4;
    if (kind_ == Predictor::not_taken) return fall_through;

    // two_bit: a taken guess needs a target, so it also needs a target buffer hit
    const std::uint32_t i = index(pc);
    const Target& t       = targets_[i];
    const bool known      = t.valid && t.pc == pc;
    if (!known) return fall_through;
    // jumps are always taken; conditional branches follow their counter
    if (!is_conditional(op) || counters_[i] >= 2) return t.target;
    return fall_through;
}

void BranchPredictor::update(Addr pc, Op op, Addr next_pc) {
    if (kind_ != Predictor::two_bit) return;
    const std::uint32_t i = index(pc);
    const bool taken      = next_pc != pc + 4;
    if (is_conditional(op)) {
        // saturating count: up when taken, down when not
        std::uint8_t& c = counters_[i];
        if (taken && c < 3) ++c;
        if (!taken && c > 0) --c;
    }
    // remember where a taken branch or jump went
    if (taken) targets_[i] = Target{true, pc, next_pc};
}

}  // namespace socsim

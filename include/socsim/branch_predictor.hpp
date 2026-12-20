#pragma once
// guesses the next pc after a branch or jump for the pipelined CPU

#include <cstdint>
#include <optional>
#include <vector>

#include "socsim/config.hpp"
#include "socsim/decoder.hpp"
#include "socsim/types.hpp"

namespace socsim {

class BranchPredictor {
public:
    // `entries` counters and target buffer slots, indexed by pc bits (power of two)
    BranchPredictor(Predictor kind, std::uint32_t entries);

    // forgets everything learned, back to weakly not taken with an empty target buffer
    void reset();

    // the guessed next pc for the control instruction `op` at `pc`,
    // or std::nullopt when the predictor makes no guess (kind none)
    std::optional<Addr> predict(Addr pc, Op op) const;

    // learns the real outcome: the branch at `pc` went to `next_pc`
    void update(Addr pc, Op op, Addr next_pc);

private:
    struct Target {
        bool valid  = false;
        Addr pc     = 0;
        Addr target = 0;
    };

    std::uint32_t index(Addr pc) const;

    Predictor kind_;
    // 2-bit saturating counters: 0, 1 = not taken; 2, 3 = taken
    std::vector<std::uint8_t> counters_;
    // last target seen per slot, tagged with the full pc
    std::vector<Target> targets_;
};

// true for jal, jalr, and the six conditional branches
bool is_control(Op op);
// true for the six conditional branches only
bool is_conditional(Op op);

}  // namespace socsim

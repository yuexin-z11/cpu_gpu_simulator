// branch predictor: guesses for each kind, 2-bit counters, and the target buffer
#include "check.hpp"
#include "socsim/branch_predictor.hpp"

using namespace socsim;

// none never guesses; not_taken always guesses pc + 4, even after a taken branch
TEST(predictor_none_and_not_taken) {
    BranchPredictor none(Predictor::none, 64);
    EXPECT(!none.predict(0x00000100u, Op::beq).has_value());

    BranchPredictor nt(Predictor::not_taken, 64);
    // beq at 0x100 taken to 0x40
    nt.update(0x00000100u, Op::beq, 0x00000040u);
    EXPECT_EQ(*nt.predict(0x00000100u, Op::beq), 0x00000104u);
}

// two_bit: starts weakly not taken; one taken flips it, two not-taken flip it back
TEST(predictor_two_bit_counters) {
    BranchPredictor p(Predictor::two_bit, 64);
    const Addr pc = 0x00000100u;
    // no target yet -> fall through
    EXPECT_EQ(*p.predict(pc, Op::bne), 0x00000104u);
    // bne at 0x100 taken to 0x40 (counter 1 -> 2)
    p.update(pc, Op::bne, 0x00000040u);
    EXPECT_EQ(*p.predict(pc, Op::bne), 0x00000040u);
    // taken again (2 -> 3), then not taken once (3 -> 2): still guesses taken
    p.update(pc, Op::bne, 0x00000040u);
    p.update(pc, Op::bne, 0x00000104u);
    EXPECT_EQ(*p.predict(pc, Op::bne), 0x00000040u);
    // not taken again (2 -> 1): now guesses fall-through
    p.update(pc, Op::bne, 0x00000104u);
    EXPECT_EQ(*p.predict(pc, Op::bne), 0x00000104u);
}

// two_bit: the target buffer is tagged, so a branch sharing a slot is not fooled
TEST(predictor_target_buffer_tag) {
    // 4 entries: 0x100 and 0x110 both use slot 0 ((pc >> 2) & 3)
    BranchPredictor p(Predictor::two_bit, 4);
    // jal at 0x100 to 0x200
    p.update(0x00000100u, Op::jal, 0x00000200u);
    EXPECT_EQ(*p.predict(0x00000100u, Op::jal), 0x00000200u);
    // a jal at 0x110 has not been seen, so it falls through
    EXPECT_EQ(*p.predict(0x00000110u, Op::jal), 0x00000114u);
    // reset forgets the target
    p.reset();
    EXPECT_EQ(*p.predict(0x00000100u, Op::jal), 0x00000104u);
}

namespace Bchaves.Formal

/-- Word size W = 2^64 for 64-bit SIMD limbs -/
def W : Nat := 2 ^ 64

/-- Exact carry-out equivalence for 64-bit unsigned limb addition:
    a + b + c_in >= W <-> (s0 < a) ∨ (c_in = 1 ∧ s = 0),
    where s0 = (a + b) % W and s = (s0 + c_in) % W. -/
theorem limb_add_carry_iff (a b c_in : Nat)
    (ha : a < W) (hb : b < W) (hc : c_in ≤ 1) :
    let s0 := (a + b) % W
    let s  := (s0 + c_in) % W
    (a + b + c_in ≥ W) ↔ (s0 < a ∨ (c_in = 1 ∧ s = 0)) := by
  dsimp
  have hW : W = 18446744073709551616 := by decide
  omega

/-- Exact borrow-out equivalence for 64-bit unsigned limb subtraction:
    a < b + b_in <-> (a < b) ∨ (b_in = 1 ∧ d0 = 0),
    where d0 = (a + W - b) % W. -/
theorem limb_sub_borrow_iff (a b b_in : Nat)
    (ha : a < W) (hb : b < W) (hbr : b_in ≤ 1) :
    let d0 := (a + W - b) % W
    (a < b + b_in) ↔ (a < b ∨ (b_in = 1 ∧ d0 = 0)) := by
  dsimp
  have hW : W = 18446744073709551616 := by decide
  omega

end Bchaves.Formal

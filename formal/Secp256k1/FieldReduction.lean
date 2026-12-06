import Secp256k1.Constants

namespace Bchaves.Formal

theorem pow256_mod_p : (2 ^ 256) % p = c := by
  rw [← p_add_c_eq_pow256]
  rw [Nat.add_mod, Nat.mod_self, Nat.zero_add, Nat.mod_mod]
  exact Nat.mod_eq_of_lt c_lt_p

/-- Crandall reduction step for 512-bit value L + H * 2^256 -/
theorem crandall_step (L H : Nat) :
    (L + H * 2 ^ 256) % p = (L + H * c) % p := by
  rw [Nat.add_mod, Nat.mul_mod, pow256_mod_p, ← Nat.mul_mod, ← Nat.add_mod]

/-- Limb-shifted reduction used in SIMD mul_mod_* for acc[4 + i] * 2^(256 + 64*i) -/
theorem limb_shifted_reduction (i h : Nat) :
    (h * 2 ^ (256 + 64 * i)) % p = ((h * c) * 2 ^ (64 * i)) % p := by
  rw [Nat.pow_add, ← Nat.mul_assoc, Nat.mul_mod]
  have h1 : (h * 2 ^ 256) % p = (h * c) % p := by
    rw [Nat.mul_mod, pow256_mod_p, ← Nat.mul_mod]
  rw [h1, ← Nat.mul_mod]

/-- Canonicalization branch equivalence: r >= p <-> r + c >= 2^256 -/
theorem canonical_add_c_iff (r : Nat) :
    r ≥ p ↔ r + c ≥ 2 ^ 256 := by
  have hp := p_add_c_eq_pow256
  omega

/-- When r >= p and r < 2^256, (r + c) % 2^256 equals r - p -/
theorem canonical_add_c_wrap (r : Nat) (hge : r ≥ p) (hlt : r < 2 ^ 256) :
    (r + c) % 2 ^ 256 = r - p := by
  have hp := p_add_c_eq_pow256
  have hbound : r + c - 2 ^ 256 < 2 ^ 256 := by omega
  have h1 : r + c = (r - p) + 2 ^ 256 := by omega
  rw [h1, Nat.add_mod, Nat.mod_self, Nat.add_zero, Nat.mod_mod]
  exact Nat.mod_eq_of_lt (by omega)

end Bchaves.Formal

import Secp256k1.Constants

namespace Bchaves.Formal

theorem beta_sq_mod_p : (beta ^ 2) % p = beta2 := by decide
theorem beta_cubed_mod_p : (beta ^ 3) % p = 1 := by decide
theorem lam_sq_mod_n : (lam ^ 2) % n = lam2 := by decide
theorem lam_cubed_mod_n : (lam ^ 3) % n = 1 := by decide

theorem lattice_det_eq_n : a1 * b2 + a2 * b1Abs = n := by decide

theorem basis1_kernel_mod_n : (a1 + (n - b1Abs) * lam) % n = 0 := by decide
theorem basis2_kernel_mod_n : (a2 + b2 * lam) % n = 0 := by decide

/-- Integer-level GLV decomposition congruence mod n:
    k1 = k - c1 * a1 - c2 * a2, k2 = c1 * b1Abs - c2 * b2
    => k1 + k2 * lam ≡ k (mod n) -/
theorem glv_decomposition_congruence (k c1 c2 : Int) :
    let k1 : Int := k - c1 * (a1 : Int) - c2 * (a2 : Int)
    let k2 : Int := c1 * (b1Abs : Int) - c2 * (b2 : Int)
    (k1 + k2 * (lam : Int)) % (n : Int) = k % (n : Int) := by
  intro k1 k2
  have h1 : ((a1 : Int) - (b1Abs : Int) * (lam : Int)) % (n : Int) = 0 := by decide
  have h2 : ((a2 : Int) + (b2 : Int) * (lam : Int)) % (n : Int) = 0 := by decide
  have hid : k1 + k2 * (lam : Int) =
      k - c1 * ((a1 : Int) - (b1Abs : Int) * (lam : Int))
        - c2 * ((a2 : Int) + (b2 : Int) * (lam : Int)) := by
    dsimp [k1, k2]
    omega
  rw [hid]
  rw [Int.sub_emod, Int.sub_emod, Int.mul_emod, Int.mul_emod, h1, h2]
  simp

end Bchaves.Formal

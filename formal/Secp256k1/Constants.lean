namespace Bchaves.Formal

/-- Secp256k1 field prime: p = 2^256 - 2^32 - 977 -/
def p : Nat := 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFC2F

/-- Secp256k1 group order n -/
def n : Nat := 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141

/-- Crandall reduction constant: c = 2^32 + 977 -/
def c : Nat := 0x1000003D1

/-- GLV endomorphism constants matching core/secp256k1.cpp -/
def beta  : Nat := 0x7AE96A2B657C07106E64479EAC3434E99CF0497512F58995C1396C28719501EE
def beta2 : Nat := 0x851695D49A83F8EF919BB86153CBCB16630FB68AED0A766A3EC693D68E6AFA40
def lam   : Nat := 0x5363AD4CC05C30E0A5261C028812645A122E22EA20816678DF02967C1B23BD72
def lam2  : Nat := 0xAC9C52B33FA3CF1F5AD9E3FD77ED9BA4A880B9FC8EC739C2E0CFC810B51283CE

/-- Babai lattice basis vectors matching core/secp256k1.cpp::decompose_glv -/
def a1    : Nat := 0x3086D221A7D46BCDE86C90E49284EB15
def b1Abs : Nat := 0xE4437ED6010E88286F547FA90ABFE4C3
def a2    : Nat := 0x114CA50F7A8E2F3F657C1108D9D44CFD8
def b2    : Nat := 0x3086D221A7D46BCDE86C90E49284EB15

theorem p_add_c_eq_pow256 : p + c = 2 ^ 256 := by decide
theorem c_lt_p : c < p := by decide
theorem p_pos : 0 < p := by decide
theorem n_pos : 0 < n := by decide

end Bchaves.Formal

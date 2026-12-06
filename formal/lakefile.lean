import Lake
open Lake DSL

package «bchaves-formal» where
  leanOptions := #[
    ⟨`autoImplicit, false⟩
  ]

@[default_target]
lean_lib «Secp256k1» where
  roots := #[`Secp256k1]

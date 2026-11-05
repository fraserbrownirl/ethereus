# Provenance: `env/eth/` NEAR port (branch eth-near)

The combined eth-near image adds the NEAR ops to the eth firmware.
Sources below come from the private ethereus-solana repo, branch
near-wip @ `4cc30ad` (all three NEAR checkpoints), directory
`chipformer/rv/env/near/`.

## Byte-identical copies (verified with `cmp` at copy time)

- `conte/sha256.h`, `conte/sha256.c` (Brad Conte public-domain
  SHA-256; upstream `B-Con/crypto-algorithms` @ `cfbde48`)
- `u128.h`, `u128.c` (u128 limbs, ours in the sol lane)
- `borsh.h`, `borsh.c` (Borsh schema v1 codec, ours)
- `b58.h` (base58 header, ours)

`b58.c` is NOT byte-identical: its scratch was shrunk for the
combined RAM budget (enc work 1024→256, digits 1420→356, dec work
1420→352; see the comments there for the equivalence proof).
Behavior is verified by gate-1 (200 b58 oracle cases, 0 mismatches).

## Transplanted into `nops.c` (near.c lines 113–1477, then edited)

`nops.c` starts as near.c's handler section verbatim (sha256,
challenge, webauthn, p256acct, b58, amount, ui, borsh, the JSON
walker, intents, 1click) plus the help text, with these edits:

- near.c mains/dispatch/buffers dropped (eth layout wins: eth_in
  at 0x100, file_buf at 0x900, eth's bridge main).
- `put`/`put_str`/`put_hex_byte`/`hex_nibble`/`file_arg` dropped
  (eth.c's copies, now non-static via `nops.h`, exist once).
- `keccak.h` is eth's own (near's port traced back here anyway).
- Staging buffers moved into `combi_scratch` (nops.h), shared with
  the EVM state: every `run` re-inits, handlers are exclusive.
- `borsh_txt`/`borsh_filetxt` share one union slot (enc and dec
  never run together); b58 staging sized to `B58_MAX_BIN`.

## Untouched by the merge

`eth.c` dispatch gains a `near <op>` branch plus the bare NEAR op
names and `help`; no eth behavior changed (eth gate-1 re-greened
on the combined image). `u128.c` stays a separate TU from
`u256.c`: re-targeting the NEAR amount/intent range checks at u256
risked behavior drift for no RAM saving (u128.c has no statics).

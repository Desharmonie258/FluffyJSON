# Vendored Kerosene addon header

| File | Source |
|---|---|
| `kerosene_addon.h` | `include/kerosene_addon.h` from Kerosene 0.14.1-alpha (Addon API 1.3) |
| `LICENSE` | Kerosene's MIT licence |

- Upstream: <https://github.com/ACDevkit/Kerosene> · <https://kerosene.gg>
- Copied verbatim; do not edit. To move to a newer Addon API, copy the new header over this one and
  rebuild. Keep `LICENSE` beside it.
- SHA-256 of `kerosene_addon.h` as vendored:
  `bba053c7b5728abcba4e61b6891ea3a6ba46038752b71c374a6ac57c65003262`

The addon only needs this one header. If a later feature has to call game natives directly, the
ViceHook SDK (`sdk/vicehook/` in the Kerosene source tree) and `ViceHook.lib` built from its
`ViceHook.def` become additional build inputs — see `docs/DEVELOPMENT.md`.

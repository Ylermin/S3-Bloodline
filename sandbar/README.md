# SandBar integration (GPL-3.0)

Independent modification of [VIctory SandBar](https://github.com/SandBar-developer/VIctory-SandBar), pinned to v0.3.0, commit `e8d65e5a41141d50a6d680f08487af5ad26371ce`.
`prepare.py` adds the S3 native callback after the native menu draw in `host.rs`. `s3_native.rs` is the tested opaque-copy variant: it supplies no independent graphics PSO or DXGI hook. It preserves runtime ownership of the command list. The compiled runtime is a modified GPLv3 work; preserve all upstream notices. Release CI archives the modified upstream source tree along with this project source. No game files are included.

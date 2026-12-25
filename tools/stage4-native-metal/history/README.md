# NativeMetal history (do not apply)

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

These one-shot patchers and partial patches record how the X1E NativeAdrenoMetalV2 changes were developed
(2026-12-02 to 12-11). They target older trees, and some of their changes were later reworked or reverted.

The source that is actually built is UniXNU/NativeMetal `f884d7e` plus
[`../patches/NativeMetal-x1e-v59.patch`](../patches/NativeMetal-x1e-v59.patch), and Mesa `85fda3b36405` plus
[`../patches/mesa-85fda3b-x1e-ir3.patch`](../patches/mesa-85fda3b-x1e-ir3.patch). Both patches are cumulative and
were checked to rebuild the maintainer's tree byte for byte. `../prepare-sources-on-mac.sh` applies them; at build time
`../build-bundle-on-mac.sh` only runs `prepare-air-sources.py`, `prepare-pm4-sources.py`, `prepare-frontend.py`
and `rust-pac-rewrite.py` on copies of the sources.

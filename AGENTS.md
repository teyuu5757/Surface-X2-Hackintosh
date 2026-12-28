# Notes for contributors and AI assistants

Read in this order: `README.md` (Chinese; English in `README.en.md`), `docs/<lang>/changelog.md`, `docs/<lang>/source-layout.md` and `CONTRIBUTING.md`. `docs/<lang>/architecture.md`, `install.md` and `benchmarks.md` come from the upstream project and describe a Lenovo Yoga Slim 7x.

Rules:
1. Never write firmware partitions; never change BootOrder (use one-shot `BootNext`); keep the Windows and Linux fallback entries. Back up the ESP and GPT before touching them.
2. Never commit `config/machine.env`, serial numbers, UUIDs, passwords, keys, private IPs or personal paths.
3. Clean room: Linux / Windows drivers and ACPI tables are specifications only; keep MIT/BSD/APSL headers; GPL stays in separate components; never commit Apple or vendor files.
4. Mark claims as measured / upstream docs / inferred. Every PR carries before/after benchmarks measured as in `docs/<lang>/benchmarks.md`.
5. Docs come in two languages (zh-CN, en); keep them in sync.
6. **Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes. Keep the clean-room and licensing boundaries in rule 3.
7. **Versions** are `<macOS version>-<port version>`, starting with `27.3-0.0.1`. Every version that goes to the Surface gets a new number and an entry in `docs/<lang>/changelog.md`: what changed, what was measured, what is not known. Do not start new milestone (M) or release candidate (rc) numbers; the old ones stay in the history, logs and records.

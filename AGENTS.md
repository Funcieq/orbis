# AGENTS.md

Guidelines for agents and contributors working in this repository.

## Language
- **Everything in this repository must be written in English**, including:
  - Source code, comments, identifiers, and error messages
  - Documentation, READMEs, and design notes
  - Commit messages
  - Test names and output messages

## Git Workflow
- Make **atomic commits**: each commit should represent a single logical change and keep the repository in a working, buildable state when possible.
- Follow **Conventional Commits**:
  - Format: `<type>(<scope>): <short imperative summary>` (scope optional when global)
  - Common types: `feat`, `fix`, `docs`, `refactor`, `test`, `chore`, `build`, `perf`
  - Examples:
    - `docs(agents): add repository language and commit guidelines`
    - `build(makefile): add orbisc, runtime, and iso targets`
    - `feat(lexer): tokenize core keywords and attributes`
    - `feat(gc): implement shadow-stack mark-and-sweep collector`
    - `test(runtime): add host-mode gc cycle collection test`
- Do not bundle unrelated changes into a single commit.

## Architecture Overview
- **`orbisc`** (compiler): written in **Go**, zero external dependencies. Targets **QBE IR** (`.ssa`).
- **Source language**: `.orb` files, `name: Type` declarations, `@nogc` / `@entry` / `@packed` / `@extern` attributes, clear separation between GC-managed `class` types and unmanaged `struct` / `*T` types.
- **Runtime (`runtime/`)**: minimal freestanding **C** (`gcc -ffreestanding`) targeting x86_64 higher-half via **Limine**.
- **GC**: non-moving precise Mark-and-Sweep collector using compiler-emitted **shadow stack** frames (`GcFrame`) and per-class `GcTypeInfo` offset maps.

## Verification
- Compiler changes: run `go test ./...`.
- Runtime / GC changes: run `make test-gc` (host-mode C test) when present.
- End-to-end kernel changes: run `make iso` and boot in QEMU (`-serial stdio -display none -no-reboot`) to verify expected serial output.

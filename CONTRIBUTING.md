# Contributing

Help is welcome, also small things like typos or a bug report.

## Bugs

Open an [issue](https://github.com/noah0x1/LoongArch64/issues/new/choose) with your Binary Ninja version. If an instruction is shown wrong, add its bytes.

## Code

New features and fixes go into the macOS version in [`macos/`](macos). The Linux version is frozen.

| File in `macos/src` | What it does |
|---|---|
| `opcodes.cpp` | table with all opcodes |
| `decode.cpp`, `ladis.cpp` | decoding, register names, aliases |
| `lift.cpp` | lifting to Binary Ninja's IL |
| `arch.cpp`, `cc.cpp` | architecture and calling conventions |
| `plt.cpp`, `types.cpp`, `split.cpp` | names of imports, libc types, merging split functions |

## Test

```sh
cd macos
make test
```

This compares the disassembler with LLVM. It needs `llvm-mc` (LLVM 18 or newer), but no Binary Ninja. If `llvm-mc` is not in your path, use `make test LLVM_MC=/path/to/llvm-mc`.

`make test-lift` checks the lifter: it calculates the lifted code of 68 integer instructions with random values and compares the results. It needs `binaryninjacore.h`, which `make header` downloads for your Binary Ninja version.

## Pull requests

Keep one topic per pull request. GitHub runs the test and builds the plugin for macOS and Linux automatically.

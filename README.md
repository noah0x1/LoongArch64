<p align="center">
  <img src="assets/banner.png" alt="LoongArch64 for Binary Ninja" width="100%">
</p>

# LoongArch64 for Binary Ninja

[![Build and test](https://github.com/noah0x1/LoongArch64/actions/workflows/build.yml/badge.svg)](https://github.com/noah0x1/LoongArch64/actions/workflows/build.yml)

Open LoongArch64 ELF files in [Binary Ninja](https://binary.ninja/) and get disassembly and decompiled code. Works on macOS (Apple Silicon and Intel) and Linux x86-64, with nothing to build.

<img width="1688" height="939" alt="Disassembly and High Level IL side by side" src="https://github.com/user-attachments/assets/8a7db11e-661e-4862-a801-d773448b775f" />

## Features

- **Disassembler** with more than 2000 opcodes, including aliases like `move`, `li.w` and `ret`, [tested against LLVM](macos/tests)
- **Decompiler support**: instructions are lifted to Binary Ninja's IL, and the ones without their own lifting show up as intrinsics
- **Names for imported functions**: `strlen` instead of `sub_...`
- **Types for `main` and common libc functions**, so you see `char*` and not just `int64_t` (macOS)
- **Merges split functions** that got cut behind a conditional branch (macOS)
- **Settings panel** in the sidebar (macOS)

## Installation

1. Open your Binary Ninja plugin folder: `Plugins > Open Plugin Folder...`
2. Clone this repo into it:
   ```sh
   git clone https://github.com/noah0x1/LoongArch64
   ```
3. Restart Binary Ninja. The log should say `LoongArch64 architecture loaded`.

Binaries for Binary Ninja 5.2, 5.3 and 6.0 are included. If you use another LoongArch64 plugin, disable it first.

<details>
<summary>Build it yourself for another Binary Ninja version</summary>

- **macOS:** run `make && make install` in the [`macos`](macos) folder. You need the Xcode Command Line Tools.
- **Linux:** run `make && make install` in the main folder.

</details>

## Versions

| | macOS | Linux |
|---|---|---|
| Status | **maintained** | **frozen**, no more updates |
| Plugin version | 1.0.0 and newer | 0.3.0 (last version) |
| CPU | Apple Silicon and Intel | x86-64 |
| Written in | C++, sidebar panel in Python | C and x86-64 Asm |
| Code | [`macos/`](macos) | [`src/`](src), [`include/`](include), [`native/`](native) |

> **Note:** the macOS version was only tested against a simulated Binary Ninja core, not in the real app yet. If something does not work, please [open an issue](https://github.com/noah0x1/LoongArch64/issues).

## Settings

Only on macOS. Click the <img src="assets/sidebar.png" width="18"> icon in the sidebar, or search for `LoongArch64` in the Binary Ninja settings.

| Setting | Default | What it does |
|---|---|---|
| Show aliases | on | `move`, `li.w`, `ret` instead of `or`, `addi.w`, `jirl` |
| Show PC-relative targets | on | shows the calculated address behind `pcaddi`, `pcalau12i` and so on |
| Numeric register names | off | `$r4` instead of `$a0` (needs a restart) |
| Number format | auto | `auto`, `hex` or `decimal` |
| Hide memory barriers | off | leaves `dbar` and `ibar` out of the decompiled code |
| Name imported functions | on | `strlen` instead of `sub_...` for PLT stubs |
| Add libc types | on | types for `main` and common libc functions |
| Merge split functions | on | the fix for [#1](https://github.com/noah0x1/LoongArch64/issues/1), also under `Plugins > LoongArch64 > Merge split functions` |

## Graph view

<img width="1688" height="939" alt="Disassembly and High Level IL in graph view" src="https://github.com/user-attachments/assets/8a3d8f08-2558-4c46-89f8-3815ebbe07fd" />

## Random questions no one asked me

**Will there be a Windows version?**
Maybe. If someone wants to help, it could be here soon.

**Will it be maintained?**
The macOS version yes. The Linux version stays as it is, because I don't use Linux anymore.

**Why LoongArch64?**
Binary Ninja doesn't support it out of the box, and I wanted to build an architecture plugin to get better at C/C++ and Asm.

**Can I help?**
Sure, that would be a big help. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

Opcode encodings were derived from GNU binutils (`opcodes/loongarch-opc.c`) and the LoongArch Reference Manual.

<sub>MIT license. Not affiliated with or endorsed by Vector 35 or Loongson. Binary Ninja is a trademark of Vector 35 Inc.; LoongArch is a trademark of Loongson Technology.</sub>

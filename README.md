SUPPORTS MACOS (APPLE SILICON + INTEL) AND LINUX X86-64

<p><img src="assets/icon.png" width="128"></p>

### _**LoongArch64**_ Plugin for [Binary Ninja](https://binary.ninja/) that work's on macOS and Linux

### Versions

| | macOS | Linux |
|---|---|---|
| Status | **maintained**, gets all new features and fixes | **frozen**, stays available but gets no more updates |
| Plugin version | 0.4.0 and newer | 0.3.0 (last version) |
| CPU | Apple Silicon (arm64) and Intel (x86-64) | x86-64 |
| Binary Ninja | 5.2, 5.3, 6.0 | 5.2, 5.3, 6.0 |
| Written in | C++, sidebar panel in Python | C and x86-64 Asm |
| Code | [`macos/`](macos) | [`src/`](src), [`include/`](include), [`native/`](native) |

Only in the macOS version:

- Fix for [#1](https://github.com/noah0x1/LoongArch64/issues/1): functions that got split behind a conditional branch (`{sub_...}` after a `bne`) are merged again. You can also run it by hand with `Plugins > LoongArch64 > Merge split functions`.
- Types for `main` and common libc functions, so you get `char*` and `void*` in the decompiled code and not just `int64_t`.
- Settings with their own panel in the sidebar (see [Settings](#settings)).

> **Note:** the macOS version was only tested against a simulated Binary Ninja core, not in the real app yet. If something does not work, open a [issue](https://github.com/noah0x1/LoongArch64/issues).

You might see some issues in the log window if it says ABI is outdated you can update it on your own with the .sh scripts, for macOS in [`macos/tools`](macos/tools) and for Linux in [`tools`](tools).

For new **features** ore **bugs** open a [issue](https://github.com/noah0x1/LoongArch64/issues).

### Settings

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
| Merge split functions | on | the fix for [#1](https://github.com/noah0x1/LoongArch64/issues/1) |

### Random questions no one asked me:

1. On what OS can i use it? 
> macOS (Apple Silicon and Intel) and Linux x86-64. The macOS version is C++ and has no Asm, the Linux version uses Asm.

2. Will there be a Version for Windows? 
> Could be i release it for Windows to. (when some one wants to help me it **could be** soon here.)

3. Will it be updated and maintained, ore is it just one version and that's it?
> The macOS version yes, the Linux version stays like it is because i dont use Linux anymore. I wanted to do a Architecture plugin that i can maintain to also learn more C/C++ and to train my Asm skills.

4. Why LoongArch64 and not something else?
> Because Binary Ninja (Binja) doesn't have any Loongarch64 and it's used a lot.

5. Would you like that some one help's you maintaining/updating the plugin with you?
> Sure would be a big help (im still in school yes normal school not a university)

### **Disassembly and High Level IL:**


<img width="1688" height="939" alt="Image" src="https://github.com/user-attachments/assets/8a7db11e-661e-4862-a801-d773448b775f" />

### **Disassembly and High Level IL in Graph View:**


<img width="1688" height="939" alt="Image" src="https://github.com/user-attachments/assets/8a3d8f08-2558-4c46-89f8-3815ebbe07fd" />

### **Installation**

1. Open your Binary Ninja plugin folder: `Plugins > Open Plugin Folder...`
2. Clone this repo into it: `git clone https://github.com/noah0x1/LoongArch64`
3. Restart Binary Ninja. The log should say `LoongArch64 architecture loaded`.
4. Other Binary Ninja version? Build it yourself: `make && make install`, on macOS in the `macos` folder (needs the Xcode Command Line Tools).

<p align="center">
  <img src="assets/banner.png" alt="LoongArch64 for Binary Ninja" width="100%">
</p>

<sub>Not affiliated with or endorsed by Vector 35 or Loongson. Binary Ninja is a trademark of Vector 35 Inc.; LoongArch is a trademark of Loongson Technology.</sub>


Opcode encodings were derived from GNU binutils (opcodes/loongarch-opc.c) and the LoongArch Reference Manual.

#pragma once

#include <binaryninjacore.h>

#include "la64.hpp"

#define LA_ARCH_NAME "LoongArch64"

// lift.cpp
bool la_lift_init();
void la_lift(BNArchitecture *arch, const la_insn &insn, BNLowLevelILFunction *il);

unsigned la_intrinsic_count();
const char *la_intrinsic_name(unsigned idx);
const std::vector<uint8_t> &la_intrinsic_inputs(unsigned idx);
const std::vector<uint8_t> &la_intrinsic_outputs(unsigned idx);

// arch.cpp
enum class la_branch : uint8_t { none, cond, b, bl, jirl, brk, ertn };
la_branch la_branch_kind(const la_insn &insn);
BNArchitecture *la_register_architecture();

// cc.cpp
BNCallingConvention *la_create_default_cc(BNArchitecture *arch);
BNCallingConvention *la_create_syscall_cc(BNArchitecture *arch);

// plt.cpp
size_t la_name_plt_stubs(BNBinaryView *view);

// types.cpp
BNType *la_libc_type(BNBinaryView *view, BNPlatform *platform, const char *name);
void la_type_main(BNBinaryView *view, BNPlatform *platform);

// split.cpp
size_t la_merge_split_functions(BNBinaryView *view, bool user);

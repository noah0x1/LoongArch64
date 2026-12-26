#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

constexpr unsigned LA_MAX_OPS = 4;
constexpr unsigned LA_NBUCKETS = 4096;

// Operand types
enum : uint8_t { LA_T_GPR, LA_T_FPR, LA_T_VR, LA_T_XR, LA_T_FCC, LA_T_FCSR, LA_T_SCR, LA_T_IMM, LA_T_UIMM, LA_T_ADDR };

// Field encodings
enum : uint8_t { LA_K_UFIELD, LA_K_SFIELD, LA_K_SPLIT21, LA_K_SPLIT26 };

// Operand slots
enum : uint8_t {
	LA_S_NONE,
	LA_S_RD, LA_S_RJ, LA_S_RK, LA_S_RA,
	LA_S_FD, LA_S_FJ, LA_S_FK, LA_S_FA,
	LA_S_VD, LA_S_VJ, LA_S_VK, LA_S_VA,
	LA_S_XD, LA_S_XJ, LA_S_XK, LA_S_XA,
	LA_S_CD, LA_S_CJ, LA_S_CA,
	LA_S_FCSRD, LA_S_FCSRJ, LA_S_SCRD, LA_S_SCRJ,
};

// Register ids, identical to the Linux version
constexpr uint32_t LA_REG_GPR(uint32_t n) { return n; }
constexpr uint32_t LA_REG_XR(uint32_t n) { return 32 + 4 * n; }
constexpr uint32_t LA_REG_VR(uint32_t n) { return 33 + 4 * n; }
constexpr uint32_t LA_REG_FPR(uint32_t n) { return 34 + 4 * n; }
constexpr uint32_t LA_REG_FPRS(uint32_t n) { return 35 + 4 * n; }
constexpr uint32_t LA_REG_FCC(uint32_t n) { return 160 + n; }
constexpr uint32_t LA_REG_FCSR(uint32_t n) { return 168 + 2 * n; }
constexpr uint32_t LA_REG_SCR(uint32_t n) { return 169 + 2 * n; }
constexpr uint32_t LA_REG_EFLAGS = 176;
constexpr uint32_t LA_REG_FTOP = 177;
constexpr uint32_t LA_REG_PC = 178;
constexpr uint32_t LA_REG_COUNT = 179;

constexpr uint32_t LA_REG_RA = 1;
constexpr uint32_t LA_REG_TP = 2;
constexpr uint32_t LA_REG_SP = 3;
constexpr uint32_t LA_REG_A(uint32_t n) { return 4 + n; }
constexpr uint32_t LA_REG_T(uint32_t n) { return 12 + n; }
constexpr uint32_t LA_REG_FP = 22;
constexpr uint32_t LA_REG_S(uint32_t n) { return 23 + n; }

struct la_spec {
	uint8_t kind = 0, type = 0, pos = 0, width = 0, shift = 0, add = 0, pcrel = 0, slot = 0;
};

struct la_opcode {
	uint32_t match;
	uint32_t mask;
	const char *name;
	const char *specs;
};

struct la_opinfo {
	uint8_t nops = 0;
	std::array<uint8_t, LA_MAX_OPS> spec{};
};

struct la_operand {
	int64_t value = 0;
	uint8_t type = 0;
	uint8_t slot = 0;
};

struct la_insn {
	uint64_t addr = 0;
	uint32_t word = 0;
	uint16_t index = 0;
	uint8_t nops = 0;
	std::array<la_operand, LA_MAX_OPS> ops{};
};

enum class la_pcrel_kind { pcaddi, pcaddu12i, pcaddu18i, pcalau12i };

extern const la_opcode la_opcodes[];
extern const unsigned la_opcode_count;

extern std::vector<la_spec> la_specs;
extern std::vector<la_opinfo> la_info;
extern std::array<uint32_t, LA_NBUCKETS + 1> la_bucket_start;
extern std::vector<uint16_t> la_bucket_list;

// ladis.cpp
bool la_init(bool numeric_registers = false);
const char *la_name(const la_insn &insn);
const char *la_reg_name(unsigned type, uint64_t value);
const char *la_alias(const la_insn &insn, std::array<la_operand, LA_MAX_OPS> &ops, unsigned &nops);
uint64_t la_pcrel_value(const la_insn &insn);

// decode.cpp
int64_t la_sext(uint64_t value, unsigned bits);
int64_t la_split21(uint32_t w);
int64_t la_split26(uint32_t w);
int la_lookup(uint32_t word);
int64_t la_extract(uint32_t word, uint64_t addr, const la_spec &spec);
bool la_decode(const uint8_t *data, size_t len, uint64_t addr, la_insn &out);
uint64_t la_pcrel(uint64_t pc, int64_t imm, la_pcrel_kind kind);

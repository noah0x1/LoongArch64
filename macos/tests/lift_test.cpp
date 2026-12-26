// Lifts instructions, calculates the resulting LLIL and compares it with what
// the LoongArch manual says. Needs binaryninjacore.h, but no Binary Ninja: the
// few core functions that the lifter calls are replaced below.
#include <bit>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <random>

#include "la64_bn.hpp"

using u64 = uint64_t;
using i64 = int64_t;
using u32 = uint32_t;
using i32 = int32_t;
using u128 = unsigned __int128;
using i128 = __int128;

// ---- Stand-in for the core -------------------------------------------------

struct Node {
	BNLowLevelILOperation op;
	size_t size;
	u64 a, b, c, d;
};
static std::vector<Node> nodes;
static std::vector<size_t> program;
static std::vector<u64> operand_lists;

size_t BNLowLevelILAddExpr(BNLowLevelILFunction *, BNLowLevelILOperation op, size_t size, uint32_t, u64 a, u64 b, u64 c, u64 d)
{
	nodes.push_back({op, size, a, b, c, d});
	return nodes.size() - 1;
}
size_t BNLowLevelILAddInstruction(BNLowLevelILFunction *, size_t expr)
{
	program.push_back(expr);
	return program.size() - 1;
}
size_t BNLowLevelILAddOperandList(BNLowLevelILFunction *, u64 *operands, size_t count)
{
	operand_lists.insert(operand_lists.end(), operands, operands + count);
	return operand_lists.size() - count;
}

// Branches are not covered by this test
[[noreturn]] static void unused(const char *name)
{
	std::fprintf(stderr, "unexpected call: %s\n", name);
	std::exit(2);
}
BNLowLevelILLabel *BNGetLowLevelILLabelForAddress(BNLowLevelILFunction *, BNArchitecture *, u64) { unused(__func__); }
void BNLowLevelILInitLabel(BNLowLevelILLabel *) { unused(__func__); }
void BNLowLevelILMarkLabel(BNLowLevelILFunction *, BNLowLevelILLabel *) { unused(__func__); }
size_t BNLowLevelILIf(BNLowLevelILFunction *, u64, BNLowLevelILLabel *, BNLowLevelILLabel *) { unused(__func__); }
size_t BNLowLevelILGoto(BNLowLevelILFunction *, BNLowLevelILLabel *) { unused(__func__); }

la_display la_display_settings() { return {}; }

// ---- LLIL calculator -------------------------------------------------------

static u64 regs[32], temps[LA_MAX_OPS];

static u128 cut(u128 v, size_t size) { return size >= 16 ? v : v & ((u128{1} << (size * 8)) - 1); }
static i128 sign(u128 v, size_t size)
{
	const unsigned shift = static_cast<unsigned>(128 - size * 8);
	return static_cast<i128>(v << shift) >> shift;
}

static u128 eval(u64 index)
{
	const Node n = nodes[index];
	const size_t s = n.size;
	const unsigned bits = static_cast<unsigned>(s * 8);
	const auto a = [&] { return cut(eval(n.a), s); };
	const auto b = [&] { return cut(eval(n.b), s); };
	const auto shift = [&] { return static_cast<unsigned>(eval(n.b)); };
	switch (n.op) {
	case LLIL_CONST: case LLIL_CONST_PTR: return cut(n.a, s);
	case LLIL_REG:         return n.a & 0x80000000u ? temps[n.a & 0x7fffffffu] : cut(regs[n.a], s);
	case LLIL_LOW_PART:    return cut(eval(n.a), s);
	case LLIL_ZX:          return cut(eval(n.a), nodes[n.a].size);
	case LLIL_SX:          return cut(static_cast<u128>(sign(eval(n.a), nodes[n.a].size)), s);
	case LLIL_ADD:         return cut(a() + b(), s);
	case LLIL_SUB:         return cut(a() - b(), s);
	case LLIL_MUL:         return cut(a() * b(), s);
	case LLIL_AND:         return a() & b();
	case LLIL_OR:          return a() | b();
	case LLIL_XOR:         return a() ^ b();
	case LLIL_NOT:         return cut(~a(), s);
	case LLIL_NEG:         return cut(-a(), s);
	case LLIL_DIVU:        return a() / b();
	case LLIL_MODU:        return a() % b();
	case LLIL_DIVS:        return cut(static_cast<u128>(sign(a(), s) / sign(b(), s)), s);
	case LLIL_MODS:        return cut(static_cast<u128>(sign(a(), s) % sign(b(), s)), s);
	case LLIL_LSL:         return cut(a() << shift(), s);
	case LLIL_LSR:         return a() >> shift();
	case LLIL_ASR:         return cut(static_cast<u128>(sign(a(), s) >> shift()), s);
	case LLIL_ROR: {
		const unsigned k = shift() % bits;
		return k ? cut(a() >> k | a() << (bits - k), s) : a();
	}
	case LLIL_CMP_E:       return a() == b();
	case LLIL_CMP_NE:      return a() != b();
	case LLIL_CMP_ULT:     return a() < b();
	case LLIL_CMP_SLT:     return sign(a(), s) < sign(b(), s);
	case LLIL_BOOL_TO_INT: return eval(n.a) != 0;
	default:
		std::fprintf(stderr, "no calculation for LLIL operation %d\n", static_cast<int>(n.op));
		std::exit(2);
	}
}

static void run()
{
	for (const size_t index : program) {
		const Node n = nodes[index];
		if (n.op == LLIL_NOP)
			continue;
		if (n.op != LLIL_SET_REG) {
			std::fprintf(stderr, "unexpected LLIL instruction %d\n", static_cast<int>(n.op));
			std::exit(2);
		}
		const u64 v = static_cast<u64>(cut(eval(n.b), n.size));
		(n.a & 0x80000000u ? temps[n.a & 0x7fffffffu] : regs[n.a]) = v;
	}
}

// ---- Expected results, written from the LoongArch Reference Manual ---------

// d, j, k: old register values. x: first immediate, y: second immediate
struct In { u64 d, j, k; i64 x, y; };
static u64 w(u64 v) { return static_cast<u64>(static_cast<i64>(static_cast<i32>(v))); }
static u64 ones(i64 n) { return n >= 64 ? ~u64{0} : (u64{1} << n) - 1; }
static u32 lo(u64 v) { return static_cast<u32>(v); }

static const std::map<std::string, std::function<u64(const In &)>> EXPECTED = {
	{"add.w", [](const In &i) { return w(i.j + i.k); }},
	{"add.d", [](const In &i) { return i.j + i.k; }},
	{"sub.w", [](const In &i) { return w(i.j - i.k); }},
	{"sub.d", [](const In &i) { return i.j - i.k; }},
	{"addi.w", [](const In &i) { return w(i.j + static_cast<u64>(i.x)); }},
	{"addi.d", [](const In &i) { return i.j + static_cast<u64>(i.x); }},
	{"addu16i.d", [](const In &i) { return i.j + (static_cast<u64>(i.x) << 16); }},
	{"and", [](const In &i) { return i.j & i.k; }},
	{"or", [](const In &i) { return i.j | i.k; }},
	{"xor", [](const In &i) { return i.j ^ i.k; }},
	{"nor", [](const In &i) { return ~(i.j | i.k); }},
	{"andn", [](const In &i) { return i.j & ~i.k; }},
	{"orn", [](const In &i) { return i.j | ~i.k; }},
	{"andi", [](const In &i) { return i.j & static_cast<u64>(i.x); }},
	{"ori", [](const In &i) { return i.j | static_cast<u64>(i.x); }},
	{"xori", [](const In &i) { return i.j ^ static_cast<u64>(i.x); }},
	{"slt", [](const In &i) { return u64{static_cast<i64>(i.j) < static_cast<i64>(i.k)}; }},
	{"sltu", [](const In &i) { return u64{i.j < i.k}; }},
	{"slti", [](const In &i) { return u64{static_cast<i64>(i.j) < i.x}; }},
	{"sltui", [](const In &i) { return u64{i.j < static_cast<u64>(i.x)}; }},
	{"maskeqz", [](const In &i) { return i.k == 0 ? 0 : i.j; }},
	{"masknez", [](const In &i) { return i.k != 0 ? 0 : i.j; }},
	{"lu12i.w", [](const In &i) { return static_cast<u64>(i.x) << 12; }},
	{"lu32i.d", [](const In &i) { return static_cast<u64>(i.x) << 32 | lo(i.d); }},
	{"lu52i.d", [](const In &i) { return static_cast<u64>(i.x) << 52 | (i.j & ones(52)); }},
	{"sll.w", [](const In &i) { return w(lo(i.j) << (i.k & 31)); }},
	{"srl.w", [](const In &i) { return w(lo(i.j) >> (i.k & 31)); }},
	{"sra.w", [](const In &i) { return w(static_cast<u64>(static_cast<i32>(i.j) >> (i.k & 31))); }},
	{"rotr.w", [](const In &i) { return w(std::rotr(lo(i.j), static_cast<int>(i.k & 31))); }},
	{"sll.d", [](const In &i) { return i.j << (i.k & 63); }},
	{"srl.d", [](const In &i) { return i.j >> (i.k & 63); }},
	{"sra.d", [](const In &i) { return static_cast<u64>(static_cast<i64>(i.j) >> (i.k & 63)); }},
	{"rotr.d", [](const In &i) { return std::rotr(i.j, static_cast<int>(i.k & 63)); }},
	{"slli.w", [](const In &i) { return w(lo(i.j) << i.x); }},
	{"srli.w", [](const In &i) { return w(lo(i.j) >> i.x); }},
	{"srai.w", [](const In &i) { return w(static_cast<u64>(static_cast<i32>(i.j) >> i.x)); }},
	{"rotri.w", [](const In &i) { return w(std::rotr(lo(i.j), static_cast<int>(i.x))); }},
	{"slli.d", [](const In &i) { return i.j << i.x; }},
	{"srli.d", [](const In &i) { return i.j >> i.x; }},
	{"srai.d", [](const In &i) { return static_cast<u64>(static_cast<i64>(i.j) >> i.x); }},
	{"rotri.d", [](const In &i) { return std::rotr(i.j, static_cast<int>(i.x)); }},
	{"alsl.w", [](const In &i) { return w((i.j << i.x) + i.k); }},
	{"alsl.wu", [](const In &i) { return u64{lo((i.j << i.x) + i.k)}; }},
	{"alsl.d", [](const In &i) { return (i.j << i.x) + i.k; }},
	{"bytepick.w", [](const In &i) { return w(((u64{lo(i.k)} << 32 | lo(i.j)) << (8 * i.x)) >> 32); }},
	{"bytepick.d", [](const In &i) { return static_cast<u64>(((u128{i.k} << 64 | i.j) << (8 * i.x)) >> 64); }},
	{"ext.w.b", [](const In &i) { return static_cast<u64>(static_cast<i64>(static_cast<int8_t>(i.j))); }},
	{"ext.w.h", [](const In &i) { return static_cast<u64>(static_cast<i64>(static_cast<int16_t>(i.j))); }},
	// x = msb, y = lsb
	{"bstrpick.w", [](const In &i) { return w(u64{lo(i.j)} >> i.y & ones(i.x - i.y + 1)); }},
	{"bstrpick.d", [](const In &i) { return i.j >> i.y & ones(i.x - i.y + 1); }},
	{"bstrins.w", [](const In &i) { const u64 m = ones(i.x - i.y + 1) << i.y; return w((i.d & ~m) | (i.j << i.y & m)); }},
	{"bstrins.d", [](const In &i) { const u64 m = ones(i.x - i.y + 1) << i.y; return (i.d & ~m) | (i.j << i.y & m); }},
	{"mul.w", [](const In &i) { return w(i.j * i.k); }},
	{"mul.d", [](const In &i) { return i.j * i.k; }},
	{"mulh.w", [](const In &i) { return static_cast<u64>((i64{static_cast<i32>(i.j)} * static_cast<i32>(i.k)) >> 32); }},
	{"mulh.wu", [](const In &i) { return w((u64{lo(i.j)} * lo(i.k)) >> 32); }},
	{"mulh.d", [](const In &i) { return static_cast<u64>((i128{static_cast<i64>(i.j)} * static_cast<i64>(i.k)) >> 64); }},
	{"mulh.du", [](const In &i) { return static_cast<u64>((u128{i.j} * i.k) >> 64); }},
	{"mulw.d.w", [](const In &i) { return static_cast<u64>(i64{static_cast<i32>(i.j)} * static_cast<i32>(i.k)); }},
	{"mulw.d.wu", [](const In &i) { return u64{lo(i.j)} * lo(i.k); }},
	{"div.w", [](const In &i) { return w(static_cast<u64>(i64{static_cast<i32>(i.j)} / static_cast<i32>(i.k))); }},
	{"mod.w", [](const In &i) { return w(static_cast<u64>(i64{static_cast<i32>(i.j)} % static_cast<i32>(i.k))); }},
	{"div.wu", [](const In &i) { return w(lo(i.j) / lo(i.k)); }},
	{"mod.wu", [](const In &i) { return w(lo(i.j) % lo(i.k)); }},
	{"div.d", [](const In &i) { return static_cast<u64>(static_cast<i64>(i.j) / static_cast<i64>(i.k)); }},
	{"mod.d", [](const In &i) { return static_cast<u64>(static_cast<i64>(i.j) % static_cast<i64>(i.k)); }},
	{"div.du", [](const In &i) { return i.j / i.k; }},
	{"mod.du", [](const In &i) { return i.j % i.k; }},
};

static std::mt19937_64 rng(1);  // fixed seed, so every run tests the same values

static u64 random_value()
{
	static constexpr u64 EDGES[] = {0, 1, ~u64{0}, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000,
	                                0x7fffffffffffffff, 0x8000000000000000, 0xffffffff80000000};
	return rng() % 3 == 0 ? EDGES[rng() % std::size(EDGES)] : rng();
}

static bool valid(std::string_view name, const In &in)
{
	if (name.substr(0, 4) == "bstr")
		return in.x >= in.y;
	if (name.substr(0, 3) != "div" && name.substr(0, 3) != "mod")
		return true;
	// Dividing by zero and MIN / -1 have no fixed result. div.w needs sign-extended inputs.
	const bool word = name.find(".w") != name.npos;
	const u64 k = word ? lo(in.k) : in.k;
	return k != 0 && !(in.k == ~u64{0} || (word && lo(in.k) == ~u32{0}));
}

static int check_values()
{
	int checked = 0, errors = 0;
	size_t found = 0;
	for (unsigned op = 0; op < la_opcode_count; op++) {
		const auto expected = EXPECTED.find(la_opcodes[op].name);
		if (expected == EXPECTED.end())
			continue;
		found++;
		for (int round = 0; round < 2000; round++) {
			const u32 word = la_opcodes[op].match | (static_cast<u32>(rng()) & ~la_opcodes[op].mask);
			const uint8_t bytes[] = {static_cast<uint8_t>(word), static_cast<uint8_t>(word >> 8),
			                         static_cast<uint8_t>(word >> 16), static_cast<uint8_t>(word >> 24)};
			la_insn insn;
			if (!la_decode(bytes, sizeof(bytes), 0x120000000, insn))
				return std::puts("decoding failed"), 1;
			for (u64 &r : regs)
				r = random_value();
			regs[0] = 0;

			In in{};
			unsigned rd = 0, imms = 0;
			for (unsigned i = 0; i < insn.nops; i++) {
				const u64 v = static_cast<u64>(insn.ops[i].value);
				switch (insn.ops[i].slot) {
				case LA_S_RD: rd = static_cast<unsigned>(v); in.d = regs[v]; break;
				case LA_S_RJ: in.j = regs[v]; break;
				case LA_S_RK: in.k = regs[v]; break;
				default:      (imms++ ? in.y : in.x) = insn.ops[i].value;
				}
			}
			if (!valid(expected->first, in))
				continue;

			nodes.clear();
			program.clear();
			la_lift(nullptr, insn, nullptr);
			run();
			checked++;
			const u64 want = rd ? expected->second(in) : 0;
			if (regs[rd] != want && errors++ < 20)
				std::printf("%08x %s: got %016" PRIx64 ", expected %016" PRIx64 "\n", word, la_name(insn), regs[rd], want);
		}
	}
	if (found != EXPECTED.size()) {
		std::printf("only %zu of %zu instructions exist\n", found, EXPECTED.size());
		errors++;
	}
	std::printf("%zu instructions, %d calculations checked, %d wrong\n", found, checked, errors);
	return errors;
}

// Intrinsics that also read their destination register
static int check_inputs()
{
	int errors = 0;
	for (const std::string_view name : {"__amcas_b", "__amcas_h", "__amcas_w", "__amcas_d", "__amcas_db_b", "__amcas_db_h",
	                                    "__amcas_db_w", "__amcas_db_d", "__sc_q"}) {
		size_t inputs = 0;
		for (unsigned i = 0; i < la_intrinsic_count(); i++)
			if (la_intrinsic_name(i) == name)
				inputs = la_intrinsic_inputs(i).size();
		if (inputs != 3) {
			std::printf("%s has %zu inputs, expected 3 (rd, rk, rj)\n", name.data(), inputs);
			errors++;
		}
	}
	return errors;
}

int main()
{
	if (!la_init() || !la_lift_init())
		return std::puts("could not build opcode tables"), 1;
	return check_inputs() + check_values() ? 1 : 0;
}

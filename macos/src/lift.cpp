#include <algorithm>
#include <optional>

#include "la64_bn.hpp"

using E = size_t;

constexpr uint64_t M64 = ~uint64_t{0};

static bool starts(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }
static bool ends(std::string_view s, std::string_view suffix)
{
	return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

static uint32_t fpr_name(unsigned n, size_t size) { return size == 4 ? LA_REG_FPRS(n) : LA_REG_FPR(n); }
static size_t fsize(std::string_view name) { return ends(name, ".s") ? 4 : 8; }

// Decoded instruction with short accessors for its operands
struct Insn {
	const la_insn &raw;
	std::string_view name;

	explicit Insn(const la_insn &insn) : raw(insn), name(la_name(insn)) {}
	unsigned reg(unsigned k) const { return static_cast<unsigned>(raw.ops[k].value); }
	int64_t val(unsigned k) const { return raw.ops[k].value; }
	uint64_t imm(unsigned k) const { return static_cast<uint64_t>(raw.ops[k].value); }
};

// Thin wrapper around the LLIL function that builds expressions
struct IL {
	BNLowLevelILFunction *fn;

	E ex(BNLowLevelILOperation op, size_t size, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0)
	{
		return BNLowLevelILAddExpr(fn, op, size, 0, a, b, c, d);
	}
	void append(E e) { BNLowLevelILAddInstruction(fn, e); }

	E un(BNLowLevelILOperation op, size_t sz, E a) { return ex(op, sz, a); }
	E bin(BNLowLevelILOperation op, size_t sz, E a, E b) { return ex(op, sz, a, b); }

	E imm(size_t sz, uint64_t v) { return ex(LLIL_CONST, sz, v); }
	E const_ptr(uint64_t v) { return ex(LLIL_CONST_PTR, 8, v); }
	E float_one(size_t sz) { return ex(LLIL_FLOAT_CONST, sz, sz == 4 ? 0x3f800000u : 0x3ff0000000000000u); }
	E reg(size_t sz, uint32_t r) { return ex(LLIL_REG, sz, r); }
	E set_reg(size_t sz, uint32_t r, E v) { return ex(LLIL_SET_REG, sz, r, v); }
	E load(size_t sz, E a) { return ex(LLIL_LOAD, sz, a); }
	E store(size_t sz, E a, E v) { return ex(LLIL_STORE, sz, a, v); }

	E nop() { return ex(LLIL_NOP, 0); }
	E undefined() { return ex(LLIL_UNDEF, 0); }
	E jump(E d) { return ex(LLIL_JUMP, 0, d); }
	E call(E d) { return ex(LLIL_CALL, 0, d); }
	E ret(E d) { return ex(LLIL_RET, 0, d); }
	E system_call() { return ex(LLIL_SYSCALL, 0); }
	E no_ret() { return ex(LLIL_NORET, 0); }
	E trap(uint64_t code) { return ex(LLIL_TRAP, 0, code); }

	E add(size_t s, E a, E b) { return bin(LLIL_ADD, s, a, b); }
	E and_(size_t s, E a, E b) { return bin(LLIL_AND, s, a, b); }
	E or_(size_t s, E a, E b) { return bin(LLIL_OR, s, a, b); }
	E xor_(size_t s, E a, E b) { return bin(LLIL_XOR, s, a, b); }
	E lsl(size_t s, E a, E b) { return bin(LLIL_LSL, s, a, b); }
	E lsr(size_t s, E a, E b) { return bin(LLIL_LSR, s, a, b); }
	E asr(size_t s, E a, E b) { return bin(LLIL_ASR, s, a, b); }
	E mul(size_t s, E a, E b) { return bin(LLIL_MUL, s, a, b); }
	E not_(size_t s, E a) { return un(LLIL_NOT, s, a); }
	E neg(size_t s, E a) { return un(LLIL_NEG, s, a); }
	E sx(size_t s, E a) { return un(LLIL_SX, s, a); }
	E zx(size_t s, E a) { return un(LLIL_ZX, s, a); }
	E low(size_t s, E a) { return un(LLIL_LOW_PART, s, a); }
	E b2i(size_t s, E a) { return un(LLIL_BOOL_TO_INT, s, a); }

	// GPR reads: $zero is always the constant 0
	E rn(unsigned n, size_t size)
	{
		if (n == 0)
			return imm(size, 0);
		const E full = reg(8, LA_REG_GPR(n));
		return size == 8 ? full : low(size, full);
	}
	E r(unsigned n) { return rn(n, 8); }
	E r32(unsigned n) { return rn(n, 4); }
	E f(unsigned n, size_t size) { return reg(size, fpr_name(n, size)); }

	// GPR writes: writes to $zero are dropped
	void set(unsigned n, E expr) { append(n == 0 ? nop() : set_reg(8, LA_REG_GPR(n), expr)); }
	void setw(unsigned n, E expr32) { set(n, sx(8, expr32)); }
	void fset(unsigned n, size_t size, E expr) { append(set_reg(size, fpr_name(n, size), expr)); }
};

using lift_fn = void (*)(BNArchitecture *arch, const Insn &in, IL &il);

static void lift_intrinsic(BNArchitecture *arch, const Insn &in, IL &il);

static const struct { std::string_view name; BNLowLevelILOperation op; bool is32; } OP3[] = {
	{ "add.w", LLIL_ADD, true },   { "add.d", LLIL_ADD, false },
	{ "sub.w", LLIL_SUB, true },   { "sub.d", LLIL_SUB, false },
	{ "and", LLIL_AND, false },    { "or", LLIL_OR, false },     { "xor", LLIL_XOR, false },
	{ "mul.w", LLIL_MUL, true },   { "mul.d", LLIL_MUL, false },
	{ "div.w", LLIL_DIVS, true },  { "div.d", LLIL_DIVS, false },
	{ "div.wu", LLIL_DIVU, true }, { "div.du", LLIL_DIVU, false },
	{ "mod.w", LLIL_MODS, true },  { "mod.d", LLIL_MODS, false },
	{ "mod.wu", LLIL_MODU, true }, { "mod.du", LLIL_MODU, false },
};

static void lift_op3(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	size_t i = 0;
	while (OP3[i].name != in.name)
		i++;
	if (in.name == "or" && rk == 0)
		il.set(rd, il.r(rj));
	else if (OP3[i].is32)
		il.setw(rd, il.bin(OP3[i].op, 4, il.r32(rj), il.r32(rk)));
	else
		il.set(rd, il.bin(OP3[i].op, 8, il.r(rj), il.r(rk)));
}

static void lift_op3_not(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	E v;
	if (in.name == "nor")
		v = il.not_(8, il.or_(8, il.r(rj), il.r(rk)));
	else if (in.name == "andn")
		v = il.and_(8, il.r(rj), il.not_(8, il.r(rk)));
	else
		v = il.or_(8, il.r(rj), il.not_(8, il.r(rk)));
	il.set(rd, v);
}

static void lift_slt(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	E b = in.raw.ops[2].slot == LA_S_RK ? il.r(in.reg(2)) : il.imm(8, in.imm(2));
	E cmp;
	if (in.name == "slt" || in.name == "slti")
		cmp = il.bin(LLIL_CMP_SLT, 8, il.r(rj), b);
	else
		cmp = il.bin(LLIL_CMP_ULT, 8, il.r(rj), b);
	il.set(rd, il.b2i(8, cmp));
}

static void lift_mask(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	E cond;
	if (in.name == "maskeqz")
		cond = il.bin(LLIL_CMP_NE, 8, il.r(rk), il.imm(8, 0));
	else
		cond = il.bin(LLIL_CMP_E, 8, il.r(rk), il.imm(8, 0));
	il.set(rd, il.and_(8, il.r(rj), il.neg(8, il.b2i(8, cond))));
}

static void lift_addi_w(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	uint64_t imm = in.imm(2);
	if (rj == 0)
		il.set(rd, il.imm(8, imm));
	else
		il.setw(rd, il.add(4, il.r32(rj), il.imm(4, imm)));
}

static void lift_addi_d(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	uint64_t imm = in.imm(2);
	if (in.name == "addu16i.d")
		imm <<= 16;
	if (rj == 0)
		il.set(rd, il.imm(8, imm));
	else if (imm == 0)
		il.set(rd, il.r(rj));
	else
		il.set(rd, il.add(8, il.r(rj), il.imm(8, imm)));
}

static void lift_logic_imm(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	uint64_t imm = in.imm(2);
	if (rj == 0 && in.name != "andi") {
		il.set(rd, il.imm(8, imm));
		return;
	}
	BNLowLevelILOperation op = in.name == "andi" ? LLIL_AND : in.name == "ori" ? LLIL_OR : LLIL_XOR;
	il.set(rd, il.bin(op, 8, il.r(rj), il.imm(8, imm)));
}

static void lift_lu12i(BNArchitecture *, const Insn &in, IL &il)
{
	il.set(in.reg(0), il.imm(8, in.imm(1) << 12));
}

static void lift_lu32i(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0);
	E low = il.and_(8, il.r(rd), il.imm(8, 0xffffffffULL));
	il.set(rd, il.or_(8, low, il.imm(8, in.imm(1) << 32)));
}

static void lift_lu52i(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	uint64_t hi = in.imm(2) << 52;
	if (rj == 0) {
		il.set(rd, il.imm(8, hi));
	} else {
		E low = il.and_(8, il.r(rj), il.imm(8, 0x000fffffffffffffULL));
		il.set(rd, il.or_(8, low, il.imm(8, hi)));
	}
}

static void lift_pcrel(BNArchitecture *, const Insn &in, IL &il)
{
	il.set(in.reg(0), il.const_ptr(la_pcrel_value(in.raw)));
}

static BNLowLevelILOperation shift_op(std::string_view name)
{
	if (starts(name, "sll"))
		return LLIL_LSL;
	if (starts(name, "srl"))
		return LLIL_LSR;
	if (starts(name, "sra"))
		return LLIL_ASR;
	return LLIL_ROR;
}

static void lift_shift_reg(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	BNLowLevelILOperation op = shift_op(in.name);
	if (ends(in.name, ".w")) {
		E amount = il.and_(8, il.r(rk), il.imm(8, 31));
		il.setw(rd, il.bin(op, 4, il.r32(rj), amount));
	} else {
		E amount = il.and_(8, il.r(rk), il.imm(8, 63));
		il.set(rd, il.bin(op, 8, il.r(rj), amount));
	}
}

static void lift_shift_imm(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	uint64_t sa = in.imm(2);
	BNLowLevelILOperation op = shift_op(in.name);
	if (ends(in.name, ".w"))
		il.setw(rd, sa == 0 ? il.r32(rj) : il.bin(op, 4, il.r32(rj), il.imm(1, sa)));
	else
		il.set(rd, sa == 0 ? il.r(rj) : il.bin(op, 8, il.r(rj), il.imm(1, sa)));
}

static void lift_alsl(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	uint64_t sa = in.imm(3);
	if (in.name == "alsl.d") {
		E v = il.lsl(8, il.r(rj), il.imm(1, sa));
		il.set(rd, rk == 0 ? v : il.add(8, v, il.r(rk)));
		return;
	}
	E v = il.lsl(4, il.r32(rj), il.imm(1, sa));
	if (rk != 0)
		v = il.add(4, v, il.r32(rk));
	if (in.name == "alsl.w")
		il.setw(rd, v);
	else
		il.set(rd, il.zx(8, v));
}

static void lift_bytepick(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	uint64_t sa = in.imm(3);
	unsigned bits = in.name == "bytepick.w" ? 32 : 64;
	size_t size = bits / 8;
	E v;
	if (sa == 0)
		v = il.rn(rk, size);
	else
		v = il.or_(size,
		          il.lsl(size, il.rn(rk, size), il.imm(1, 8 * sa)),
		          il.lsr(size, il.rn(rj, size), il.imm(1, bits - 8 * sa)));
	if (size == 4)
		il.setw(rd, v);
	else
		il.set(rd, v);
}

static void lift_ext(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = in.name == "ext.w.b" ? 1 : 2;
	il.set(in.reg(0), il.sx(8, il.rn(in.reg(1), size)));
}

static void lift_bstr(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	int64_t msb = in.val(2), lsb = in.val(3);
	if (msb < lsb) {
		il.append(il.undefined());
		return;
	}
	size_t size = ends(in.name, ".w") ? 4 : 8;
	uint64_t full = size == 8 ? M64 : (1ULL << (size * 8)) - 1;
	unsigned width = (unsigned)(msb - lsb + 1);
	uint64_t field = width >= 64 ? M64 : (1ULL << width) - 1;

	if (starts(in.name, "bstrpick")) {
		if (size == 8 && lsb == 0 && (width == 8 || width == 16 || width == 32)) {
			il.set(rd, il.zx(8, il.rn(rj, width / 8)));
			return;
		}
		E v = il.rn(rj, size);
		if (lsb)
			v = il.lsr(size, v, il.imm(1, (uint64_t)lsb));
		if ((uint64_t)msb != size * 8 - 1)
			v = il.and_(size, v, il.imm(size, field));
		if (size == 4)
			il.setw(rd, v);
		else
			il.set(rd, v);
		return;
	}

	uint64_t mask = field << lsb;
	E src = il.rn(rj, size);
	if (lsb)
		src = il.lsl(size, src, il.imm(1, (uint64_t)lsb));
	E v = il.or_(size,
	            il.and_(size, il.rn(rd, size), il.imm(size, ~mask & full)),
	            il.and_(size, src, il.imm(size, mask)));
	if (size == 4)
		il.setw(rd, v);
	else
		il.set(rd, v);
}

static void lift_mulx(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1), rk = in.reg(2);
	const std::string_view n = in.name;
	if (n == "mulh.d" || n == "mulh.du") {
		bool s = n == "mulh.d";
		BNLowLevelILOperation ext = s ? LLIL_SX : LLIL_ZX;
		BNLowLevelILOperation shr = s ? LLIL_ASR : LLIL_LSR;
		E prod = il.mul(16, il.un(ext, 16, il.r(rj)), il.un(ext, 16, il.r(rk)));
		il.set(rd, il.low(8, il.bin(shr, 16, prod, il.imm(1, 64))));
		return;
	}
	bool is_signed = n == "mulh.w" || n == "mulw.d.w";
	BNLowLevelILOperation ext = is_signed ? LLIL_SX : LLIL_ZX;
	E prod = il.mul(8, il.un(ext, 8, il.r32(rj)), il.un(ext, 8, il.r32(rk)));
	if (starts(n, "mulw"))
		il.set(rd, prod);
	else if (is_signed)
		il.set(rd, il.asr(8, prod, il.imm(1, 32)));
	else
		il.setw(rd, il.low(4, il.lsr(8, prod, il.imm(1, 32))));
}

// "ld.bu" -> 1, "st.d" -> 8: access size from the mnemonic suffix
static size_t suffix_size(std::string_view name, bool *is_unsigned = nullptr)
{
	const size_t dot = name.find('.');
	std::string_view s = dot == name.npos ? std::string_view{} : name.substr(dot + 1);
	s = s.substr(0, s.find('.'));
	if (is_unsigned)
		*is_unsigned = !s.empty() && s.back() == 'u';
	switch (s.empty() ? '\0' : s[0]) {
	case 'b': return 1;
	case 'h': return 2;
	case 'w': return 4;
	default:  return 8;
	}
}

static constexpr std::string_view BOUNDED[] = {"ldgt", "ldle", "stgt", "stle", "fldgt", "fldle", "fstgt", "fstle"};

static E mem_addr(IL &il, const Insn &in)
{
	unsigned base = in.reg(1);
	bool bounded = false;
	for (const auto prefix : BOUNDED)
		bounded |= starts(in.name, prefix);
	if (in.raw.nops == 2 || bounded)
		return il.r(base);
	if (in.raw.ops[2].slot == LA_S_RK)
		return il.add(8, il.r(base), il.r(in.reg(2)));
	if (base == 0)
		return il.const_ptr(in.imm(2));
	if (in.val(2) == 0)
		return il.r(base);
	return il.add(8, il.r(base), il.imm(8, in.imm(2)));
}

static void lift_load(BNArchitecture *, const Insn &in, IL &il)
{
	bool u;
	size_t size = suffix_size(in.name, &u);
	E v = il.load(size, mem_addr(il, in));
	if (size != 8)
		v = u ? il.zx(8, v) : il.sx(8, v);
	il.set(in.reg(0), v);
}

static void lift_store(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = suffix_size(in.name);
	unsigned rd = in.reg(0);
	il.append(il.store(size, mem_addr(il, in), il.rn(rd, size)));
	if (starts(in.name, "sc.") || starts(in.name, "screl."))
		il.set(rd, il.imm(8, 1));
}

static void lift_amo(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rk = in.reg(1), rj = in.reg(2);
	const std::string_view op_name = in.name.substr(2);
	size_t size = suffix_size(in.name);
	uint32_t old = LLIL_TEMP(0);
	il.append(il.set_reg(size, old, il.load(size, il.r(rj))));
	E nw;
	if (starts(op_name, "swap"))
		nw = il.rn(rk, size);
	else {
		BNLowLevelILOperation op = starts(op_name, "add") ? LLIL_ADD
		                         : starts(op_name, "and") ? LLIL_AND
		                         : starts(op_name, "or")  ? LLIL_OR : LLIL_XOR;
		nw = il.bin(op, size, il.reg(size, old), il.rn(rk, size));
	}
	il.append(il.store(size, il.r(rj), nw));
	if (rd != 0) {
		E v = il.reg(size, old);
		il.set(rd, size == 8 ? v : il.sx(8, v));
	}
}

static void lift_prefetch(BNArchitecture *, const Insn &, IL &il)
{
	il.append(il.nop());
}

static void cond_branch(BNArchitecture *arch, IL &il, E cond, uint64_t target, uint64_t fallthrough)
{
	BNLowLevelILLabel tl, fl;
	BNLowLevelILLabel *t = BNGetLowLevelILLabelForAddress(il.fn, arch, target);
	BNLowLevelILLabel *fal = BNGetLowLevelILLabelForAddress(il.fn, arch, fallthrough);
	bool new_t = t == nullptr, new_f = fal == nullptr;
	if (new_t) {
		BNLowLevelILInitLabel(&tl);
		t = &tl;
	}
	if (new_f) {
		BNLowLevelILInitLabel(&fl);
		fal = &fl;
	}
	il.append(BNLowLevelILIf(il.fn, cond, t, fal));
	if (new_t) {
		BNLowLevelILMarkLabel(il.fn, t);
		il.append(il.jump(il.const_ptr(target)));
	}
	if (new_f)
		BNLowLevelILMarkLabel(il.fn, fal);
}

static void lift_bcc(BNArchitecture *arch, const Insn &in, IL &il)
{
	static const struct { std::string_view name; BNLowLevelILOperation op; } BCOND[] = {
		{ "beq", LLIL_CMP_E },    { "bne", LLIL_CMP_NE },
		{ "blt", LLIL_CMP_SLT },  { "bge", LLIL_CMP_SGE },
		{ "bltu", LLIL_CMP_ULT }, { "bgeu", LLIL_CMP_UGE },
	};
	unsigned rj = in.reg(0), rd = in.reg(1);
	size_t i = 0;
	while (BCOND[i].name != in.name)
		i++;
	E cond = il.bin(BCOND[i].op, 8, il.r(rj), il.r(rd));
	cond_branch(arch, il, cond, in.imm(2), in.raw.addr + 4);
}

static void lift_bccz(BNArchitecture *arch, const Insn &in, IL &il)
{
	BNLowLevelILOperation op = in.name == "beqz" ? LLIL_CMP_E : LLIL_CMP_NE;
	cond_branch(arch, il, il.bin(op, 8, il.r(in.reg(0)), il.imm(8, 0)), in.imm(1), in.raw.addr + 4);
}

static void lift_bcfp(BNArchitecture *arch, const Insn &in, IL &il)
{
	BNLowLevelILOperation op = in.name == "bceqz" ? LLIL_CMP_E : LLIL_CMP_NE;
	E cond = il.bin(op, 1, il.reg(1, LA_REG_FCC(in.reg(0))), il.imm(1, 0));
	cond_branch(arch, il, cond, in.imm(1), in.raw.addr + 4);
}

static void lift_b(BNArchitecture *arch, const Insn &in, IL &il)
{
	uint64_t target = in.imm(0);
	BNLowLevelILLabel *label = BNGetLowLevelILLabelForAddress(il.fn, arch, target);
	if (label)
		il.append(BNLowLevelILGoto(il.fn, label));
	else
		il.append(il.jump(il.const_ptr(target)));
}

static void lift_bl(BNArchitecture *, const Insn &in, IL &il)
{
	il.append(il.call(il.const_ptr(in.imm(0))));
}

static void lift_jirl(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned rd = in.reg(0), rj = in.reg(1);
	int64_t off = in.val(2);
	E dest = off == 0 ? il.r(rj) : il.add(8, il.r(rj), il.imm(8, (uint64_t)off));
	if (rd == 1) {
		il.append(il.call(dest));
	} else if (rd == 0) {
		if (rj == 1 && off == 0)
			il.append(il.ret(dest));
		else
			il.append(il.jump(dest));
	} else {
		uint32_t tmp = LLIL_TEMP(0);
		il.append(il.set_reg(8, tmp, dest));
		il.append(il.set_reg(8, LA_REG_GPR(rd), il.const_ptr(in.raw.addr + 4)));
		il.append(il.jump(il.reg(8, tmp)));
	}
}

static void lift_syscall(BNArchitecture *, const Insn &, IL &il)
{
	il.append(il.system_call());
}

static void lift_break(BNArchitecture *arch, const Insn &in, IL &il)
{
	int64_t code = in.val(0);
	if (code == 0 || code == 6 || code == 7)
		il.append(il.trap((uint64_t)code));
	else
		lift_intrinsic(arch, in, il);
}

static void lift_ertn(BNArchitecture *arch, const Insn &in, IL &il)
{
	lift_intrinsic(arch, in, il);
	il.append(il.no_ret());
}

static void lift_fload(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = fsize(in.name);
	il.fset(in.reg(0), size, il.load(size, mem_addr(il, in)));
}

static void lift_fstore(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = fsize(in.name);
	il.append(il.store(size, mem_addr(il, in), il.f(in.reg(0), size)));
}

static void lift_farith(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = fsize(in.name);
	BNLowLevelILOperation op = starts(in.name, "fadd.") ? LLIL_FADD
	                         : starts(in.name, "fsub.") ? LLIL_FSUB
	                         : starts(in.name, "fmul.") ? LLIL_FMUL : LLIL_FDIV;
	il.fset(in.reg(0), size, il.bin(op, size, il.f(in.reg(1), size), il.f(in.reg(2), size)));
}

static void lift_fma(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = fsize(in.name);
	const std::string_view base = in.name.substr(0, in.name.find('.'));
	E prod = il.bin(LLIL_FMUL, size, il.f(in.reg(1), size), il.f(in.reg(2), size));
	BNLowLevelILOperation op = ends(base, "madd") ? LLIL_FADD : LLIL_FSUB;
	E v = il.bin(op, size, prod, il.f(in.reg(3), size));
	if (starts(base, "fnm"))
		v = il.un(LLIL_FNEG, size, v);
	il.fset(in.reg(0), size, v);
}

static void lift_funary(BNArchitecture *, const Insn &in, IL &il)
{
	size_t size = fsize(in.name);
	const std::string_view n = in.name;
	E src = il.f(in.reg(1), size);
	E v;
	if (starts(n, "fabs."))
		v = il.un(LLIL_FABS, size, src);
	else if (starts(n, "fneg."))
		v = il.un(LLIL_FNEG, size, src);
	else if (starts(n, "fsqrt."))
		v = il.un(LLIL_FSQRT, size, src);
	else if (starts(n, "fmov."))
		v = src;
	else if (starts(n, "frecip."))
		v = il.bin(LLIL_FDIV, size, il.float_one(size), src);
	else if (starts(n, "frsqrt."))
		v = il.bin(LLIL_FDIV, size, il.float_one(size), il.un(LLIL_FSQRT, size, src));
	else
		v = il.un(LLIL_ROUND_TO_INT, size, src);
	il.fset(in.reg(0), size, v);
}

static void lift_fmoves(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned d = in.reg(0), s = in.reg(1);
	const std::string_view n = in.name;
	if (n == "movgr2fr.w") {
		il.fset(d, 4, il.r32(s));
	} else if (n == "movgr2fr.d") {
		il.fset(d, 8, il.r(s));
	} else if (n == "movgr2frh.w") {
		E hi = il.lsl(8, il.zx(8, il.r32(s)), il.imm(1, 32));
		il.fset(d, 8, il.or_(8, hi, il.zx(8, il.f(d, 4))));
	} else if (n == "movfr2gr.s") {
		il.set(d, il.sx(8, il.f(s, 4)));
	} else if (n == "movfr2gr.d") {
		il.set(d, il.f(s, 8));
	} else if (n == "movfrh2gr.s") {
		il.setw(d, il.low(4, il.lsr(8, il.f(s, 8), il.imm(1, 32))));
	} else if (n == "movgr2fcsr") {
		il.append(il.set_reg(4, LA_REG_FCSR(d), il.r32(s)));
	} else if (n == "movfcsr2gr") {
		il.set(d, il.sx(8, il.reg(4, LA_REG_FCSR(s))));
	} else if (n == "movfr2cf") {
		il.append(il.set_reg(1, LA_REG_FCC(d),
		                         il.and_(1, il.low(1, il.f(s, 8)), il.imm(1, 1))));
	} else if (n == "movgr2cf") {
		il.append(il.set_reg(1, LA_REG_FCC(d), il.and_(1, il.rn(s, 1), il.imm(1, 1))));
	} else if (n == "movcf2fr") {
		il.fset(d, 8, il.zx(8, il.reg(1, LA_REG_FCC(s))));
	} else {
		il.set(d, il.zx(8, il.reg(1, LA_REG_FCC(s))));
	}
}

static void lift_fconv(BNArchitecture *, const Insn &in, IL &il)
{
	const size_t dot = in.name.find('.');
	const char dst_t = in.name[dot + 1], src_t = in.name[dot + 3];
	size_t dsize = (dst_t == 's' || dst_t == 'w') ? 4 : 8;
	size_t ssize = (src_t == 's' || src_t == 'w') ? 4 : 8;
	E src = il.f(in.reg(1), ssize);
	if (starts(in.name, "fcvt"))
		il.fset(in.reg(0), dsize, il.un(LLIL_FLOAT_CONV, dsize, src));
	else
		il.fset(in.reg(0), dsize, il.un(LLIL_INT_TO_FLOAT, dsize, src));
}

struct ftint_op {
	enum { current, floor, ceil, zero, nearest } mode;
	char dst, src;
};

static std::optional<ftint_op> match_ftint(std::string_view n)
{
	if (!starts(n, "ftint"))
		return std::nullopt;
	n.remove_prefix(5);
	auto mode = ftint_op::current;
	if (starts(n, "rm."))
		mode = ftint_op::floor;
	else if (starts(n, "rp."))
		mode = ftint_op::ceil;
	else if (starts(n, "rz."))
		mode = ftint_op::zero;
	else if (starts(n, "rne."))
		mode = ftint_op::nearest;
	n.remove_prefix(std::min(n.find('.'), n.size()));
	if (n.size() != 4 || n[0] != '.' || (n[1] != 'w' && n[1] != 'l') || n[2] != '.' || (n[3] != 's' && n[3] != 'd'))
		return std::nullopt;
	return ftint_op{mode, n[1], n[3]};
}

static void lift_ftint(BNArchitecture *, const Insn &in, IL &il)
{
	const auto op = *match_ftint(in.name);
	size_t ssize = op.src == 's' ? 4 : 8;
	size_t dsize = op.dst == 'w' ? 4 : 8;
	E src = il.f(in.reg(1), ssize);
	if (op.mode == ftint_op::floor)
		src = il.un(LLIL_FLOOR, ssize, src);
	else if (op.mode == ftint_op::ceil)
		src = il.un(LLIL_CEIL, ssize, src);
	else if (op.mode != ftint_op::zero)
		src = il.un(LLIL_ROUND_TO_INT, ssize, src);
	il.fset(in.reg(0), dsize, il.un(LLIL_FLOAT_TO_INT, dsize, src));
}

struct fcmp_op {
	std::string_view cond;
	char fmt;
};

static std::optional<fcmp_op> match_fcmp(std::string_view n)
{
	if (!starts(n, "fcmp.") || n.size() < 9 || (n[5] != 'c' && n[5] != 's'))
		return std::nullopt;
	n.remove_prefix(6);
	const size_t dot = n.find('.');
	if (dot == 0 || dot == n.npos || dot + 2 != n.size() || (n.back() != 's' && n.back() != 'd'))
		return std::nullopt;
	return fcmp_op{n.substr(0, dot), n.back()};
}

static E fcmp_cmp(IL &il, BNLowLevelILOperation op, size_t size, unsigned fj, unsigned fk)
{
	return il.b2i(1, il.bin(op, size, il.f(fj, size), il.f(fk, size)));
}

static E fcmp_inv(IL &il, BNLowLevelILOperation op, size_t size, unsigned fj, unsigned fk)
{
	return il.xor_(1, fcmp_cmp(il, op, size, fj, fk), il.imm(1, 1));
}

static void lift_fcmp(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned cd = in.reg(0), fj = in.reg(1), fk = in.reg(2);
	const auto [cond, fmt] = *match_fcmp(in.name);
	size_t size = fmt == 's' ? 4 : 8;
	E v;
	if (cond == "af")
		v = il.imm(1, 0);
	else if (cond == "lt")
		v = fcmp_cmp(il, LLIL_FCMP_LT, size, fj, fk);
	else if (cond == "eq")
		v = fcmp_cmp(il, LLIL_FCMP_E, size, fj, fk);
	else if (cond == "le")
		v = fcmp_cmp(il, LLIL_FCMP_LE, size, fj, fk);
	else if (cond == "un")
		v = fcmp_cmp(il, LLIL_FCMP_UO, size, fj, fk);
	else if (cond == "or")
		v = fcmp_cmp(il, LLIL_FCMP_O, size, fj, fk);
	else if (cond == "ult")
		v = fcmp_inv(il, LLIL_FCMP_GE, size, fj, fk);
	else if (cond == "ule")
		v = fcmp_inv(il, LLIL_FCMP_GT, size, fj, fk);
	else if (cond == "une")
		v = fcmp_cmp(il, LLIL_FCMP_NE, size, fj, fk);
	else if (cond == "ueq")
		v = il.or_(1, fcmp_cmp(il, LLIL_FCMP_E, size, fj, fk), fcmp_cmp(il, LLIL_FCMP_UO, size, fj, fk));
	else if (cond == "ne")
		v = il.or_(1, fcmp_cmp(il, LLIL_FCMP_LT, size, fj, fk), fcmp_cmp(il, LLIL_FCMP_GT, size, fj, fk));
	else {
		il.append(il.undefined());
		return;
	}
	il.append(il.set_reg(1, LA_REG_FCC(cd), v));
}

static void lift_fsel(BNArchitecture *, const Insn &in, IL &il)
{
	unsigned fd = in.reg(0), fj = in.reg(1), fk = in.reg(2), ca = in.reg(3);
	BNLowLevelILLabel t, fl, done;
	BNLowLevelILInitLabel(&t);
	BNLowLevelILInitLabel(&fl);
	BNLowLevelILInitLabel(&done);
	E cond = il.bin(LLIL_CMP_NE, 1, il.reg(1, LA_REG_FCC(ca)), il.imm(1, 0));
	il.append(BNLowLevelILIf(il.fn, cond, &t, &fl));
	BNLowLevelILMarkLabel(il.fn, &t);
	il.fset(fd, 8, il.f(fk, 8));
	il.append(BNLowLevelILGoto(il.fn, &done));
	BNLowLevelILMarkLabel(il.fn, &fl);
	il.fset(fd, 8, il.f(fj, 8));
	il.append(BNLowLevelILGoto(il.fn, &done));
	BNLowLevelILMarkLabel(il.fn, &done);
}

static void lift_vload(BNArchitecture *, const Insn &in, IL &il)
{
	bool x = in.name[0] == 'x';
	size_t size = x ? 32 : 16;
	uint32_t reg = x ? LA_REG_XR(in.reg(0)) : LA_REG_VR(in.reg(0));
	il.append(il.set_reg(size, reg, il.load(size, mem_addr(il, in))));
}

static void lift_vstore(BNArchitecture *, const Insn &in, IL &il)
{
	bool x = in.name[0] == 'x';
	size_t size = x ? 32 : 16;
	uint32_t reg = x ? LA_REG_XR(in.reg(0)) : LA_REG_VR(in.reg(0));
	il.append(il.store(size, mem_addr(il, in), il.reg(size, reg)));
}

static void lift_vrepli(BNArchitecture *arch, const Insn &in, IL &il)
{
	if (in.val(1) != 0) {
		lift_intrinsic(arch, in, il);
		return;
	}
	bool x = in.name[0] == 'x';
	size_t size = x ? 32 : 16;
	uint32_t reg = x ? LA_REG_XR(in.reg(0)) : LA_REG_VR(in.reg(0));
	il.append(il.set_reg(size, reg, il.imm(size, 0)));
}

static void lift_barrier(BNArchitecture *arch, const Insn &in, IL &il)
{
	if (la_display_settings().hide_barriers)
		il.append(il.nop());
	else
		lift_intrinsic(arch, in, il);
}

struct op_sig {
	uint16_t intrinsic = 0;
	std::vector<uint8_t> out, in;               // operand indices
	std::array<uint8_t, LA_MAX_OPS> size{};     // operand sizes in bytes
};

struct intrinsic_info {
	std::string name;
	std::vector<uint8_t> in_size, out_size;
};

static std::vector<op_sig> g_sig;
static std::vector<intrinsic_info> g_intr;
static std::vector<lift_fn> g_lifters;

static bool rlra_ni(std::string_view p)
{
	if (!starts(p, "rl") && !starts(p, "ra"))
		return false;
	p.remove_prefix(2);
	return starts(p, "rni.") || starts(p, "ni.");
}

// Instructions whose destination operand is also an input
static bool reads_dest(std::string_view m)
{
	const std::string_view p = starts(m, "x") ? m.substr(1) : m;
	if (starts(p, "v")) {
		const std::string_view q = p.substr(1);
		for (const std::string_view alt : {"madd", "msub", "shuf.h", "shuf.w", "shuf.d", "shuf4i.d", "permi.w", "permi.q",
		                                   "extrins", "bitseli", "insgr2vr", "frstp"})
			if (starts(q, alt))
				return true;
		if ((starts(q, "ss") && rlra_ni(q.substr(2))) || (starts(q, "s") && rlra_ni(q.substr(1))))
			return true;
	}
	// amcas compares memory with rd, sc.q stores rd as the low half
	if (starts(m, "amcas") || m == "sc.q")
		return true;
	return starts(m, "xvinsve0") || starts(m, "csrwr") || starts(m, "csrxchg") ||
	       starts(m, "gcsrwr") || starts(m, "gcsrxchg") || starts(m, "x86settag");
}

static uint8_t operand_size(std::string_view mnemonic, uint8_t slot)
{
	switch (slot) {
	case LA_S_FD: case LA_S_FJ: case LA_S_FK: case LA_S_FA:
		return static_cast<uint8_t>(fsize(mnemonic));
	case LA_S_VD: case LA_S_VJ: case LA_S_VK: case LA_S_VA:
		return 16;
	case LA_S_XD: case LA_S_XJ: case LA_S_XK: case LA_S_XA:
		return 32;
	case LA_S_CD: case LA_S_CJ: case LA_S_CA:
		return 1;
	case LA_S_FCSRD: case LA_S_FCSRJ:
		return 4;
	default:
		return 8;
	}
}

static op_sig signature(unsigned idx)
{
	const std::string_view m = la_opcodes[idx].name;
	const la_opinfo &info = la_info[idx];
	op_sig s;
	for (unsigned i = 0; i < info.nops; i++)
		s.size[i] = operand_size(m, la_specs[info.spec[i]].slot);

	if (m == "rdtimel.w" || m == "rdtimeh.w" || m == "rdtime.d") {
		s.out = {0, 1};
		return s;
	}
	const uint8_t slot0 = info.nops ? la_specs[info.spec[0]].slot : uint8_t{LA_S_NONE};
	const bool dest = slot0 == LA_S_RD || slot0 == LA_S_FD || slot0 == LA_S_VD || slot0 == LA_S_XD ||
	                  slot0 == LA_S_CD || slot0 == LA_S_FCSRD || slot0 == LA_S_SCRD;
	const bool store_like = starts(m, "st") || starts(m, "fst") || starts(m, "vst") ||
	                        starts(m, "xvst") || starts(m, "iocsrwr");
	uint8_t first_in = 0;
	if (dest && !store_like) {
		s.out = {0};
		first_in = reads_dest(m) ? 0 : 1;
	}
	for (uint8_t i = first_in; i < info.nops; i++)
		s.in.push_back(i);
	return s;
}

static uint32_t reg_for(const la_operand &op, size_t size)
{
	const unsigned v = static_cast<unsigned>(op.value);
	switch (op.type) {
	case LA_T_FPR:  return fpr_name(v, size);
	case LA_T_VR:   return LA_REG_VR(v);
	case LA_T_XR:   return LA_REG_XR(v);
	case LA_T_FCC:  return LA_REG_FCC(v);
	case LA_T_FCSR: return LA_REG_FCSR(v);
	case LA_T_SCR:  return LA_REG_SCR(v);
	default:        return LA_REG_GPR(v);
	}
}

static void lift_intrinsic(BNArchitecture *, const Insn &in, IL &il)
{
	const op_sig &s = g_sig[in.raw.index];
	std::vector<uint64_t> outputs, params;

	for (const uint8_t i : s.out) {
		const la_operand &op = in.raw.ops[i];
		outputs.push_back(op.type == LA_T_GPR && op.value == 0 ? LLIL_TEMP(i) : reg_for(op, s.size[i]));
	}
	for (const uint8_t i : s.in) {
		const la_operand &op = in.raw.ops[i];
		if (op.type == LA_T_GPR)
			params.push_back(il.r(in.reg(i)));
		else if (op.type == LA_T_IMM || op.type == LA_T_UIMM)
			params.push_back(il.imm(8, in.imm(i)));
		else if (op.type == LA_T_ADDR)
			params.push_back(il.const_ptr(in.imm(i)));
		else
			params.push_back(il.reg(s.size[i], reg_for(op, s.size[i])));
	}
	const E call_param = il.ex(LLIL_CALL_PARAM, 0, params.size(),
	                           BNLowLevelILAddOperandList(il.fn, params.data(), params.size()));
	il.append(il.ex(LLIL_INTRINSIC, 0, outputs.size(),
	                BNLowLevelILAddOperandList(il.fn, outputs.data(), outputs.size()), s.intrinsic, call_param));
}

unsigned la_intrinsic_count() { return static_cast<unsigned>(g_intr.size()); }

const char *la_intrinsic_name(unsigned idx) { return idx < g_intr.size() ? g_intr[idx].name.c_str() : nullptr; }

static const std::vector<uint8_t> no_operands;

const std::vector<uint8_t> &la_intrinsic_inputs(unsigned idx)
{
	return idx < g_intr.size() ? g_intr[idx].in_size : no_operands;
}

const std::vector<uint8_t> &la_intrinsic_outputs(unsigned idx)
{
	return idx < g_intr.size() ? g_intr[idx].out_size : no_operands;
}

static const struct { lift_fn fn; std::vector<std::string_view> names; } LIFTERS[] = {
	{ lift_op3, { "add.w", "add.d", "sub.w", "sub.d", "and", "or", "xor", "mul.w", "mul.d",
	                          "div.w", "div.d", "div.wu", "div.du", "mod.w", "mod.d", "mod.wu", "mod.du" } },
	{ lift_op3_not, { "nor", "andn", "orn" } },
	{ lift_slt, { "slt", "sltu", "slti", "sltui" } },
	{ lift_mask, { "maskeqz", "masknez" } },
	{ lift_addi_w, { "addi.w" } },
	{ lift_addi_d, { "addi.d", "addu16i.d" } },
	{ lift_logic_imm, { "andi", "ori", "xori" } },
	{ lift_lu12i, { "lu12i.w" } },
	{ lift_lu32i, { "lu32i.d" } },
	{ lift_lu52i, { "lu52i.d" } },
	{ lift_pcrel, { "pcaddi", "pcaddu12i", "pcaddu18i", "pcalau12i" } },
	{ lift_shift_reg, { "sll.w", "srl.w", "sra.w", "rotr.w", "sll.d", "srl.d", "sra.d", "rotr.d" } },
	{ lift_shift_imm, { "slli.w", "srli.w", "srai.w", "rotri.w",
	                                      "slli.d", "srli.d", "srai.d", "rotri.d" } },
	{ lift_alsl, { "alsl.w", "alsl.wu", "alsl.d" } },
	{ lift_bytepick, { "bytepick.w", "bytepick.d" } },
	{ lift_ext, { "ext.w.b", "ext.w.h" } },
	{ lift_bstr, { "bstrins.w", "bstrins.d", "bstrpick.w", "bstrpick.d" } },
	{ lift_mulx, { "mulh.w", "mulh.wu", "mulw.d.w", "mulw.d.wu", "mulh.d", "mulh.du" } },
	{ lift_load, { "ld.b", "ld.h", "ld.w", "ld.d", "ld.bu", "ld.hu", "ld.wu",
	                            "ldx.b", "ldx.h", "ldx.w", "ldx.d", "ldx.bu", "ldx.hu", "ldx.wu",
	                            "ldgt.b", "ldgt.h", "ldgt.w", "ldgt.d", "ldle.b", "ldle.h", "ldle.w", "ldle.d",
	                            "ldptr.w", "ldptr.d", "ll.w", "ll.d", "llacq.w", "llacq.d" } },
	{ lift_store, { "st.b", "st.h", "st.w", "st.d", "stx.b", "stx.h", "stx.w", "stx.d",
	                              "stgt.b", "stgt.h", "stgt.w", "stgt.d", "stle.b", "stle.h", "stle.w", "stle.d",
	                              "stptr.w", "stptr.d", "sc.w", "sc.d", "screl.w", "screl.d" } },
	{ lift_amo, {
		"amswap.b", "amswap.h", "amswap.w", "amswap.d", "amswap_db.b", "amswap_db.h", "amswap_db.w", "amswap_db.d",
		"amadd.b", "amadd.h", "amadd.w", "amadd.d", "amadd_db.b", "amadd_db.h", "amadd_db.w", "amadd_db.d",
		"amand.b", "amand.h", "amand.w", "amand.d", "amand_db.b", "amand_db.h", "amand_db.w", "amand_db.d",
		"amor.b", "amor.h", "amor.w", "amor.d", "amor_db.b", "amor_db.h", "amor_db.w", "amor_db.d",
		"amxor.b", "amxor.h", "amxor.w", "amxor.d", "amxor_db.b", "amxor_db.h", "amxor_db.w", "amxor_db.d" } },
	{ lift_prefetch, { "preld", "preldx" } },
	{ lift_barrier, { "dbar", "ibar" } },
	{ lift_bcc, { "beq", "bne", "blt", "bge", "bltu", "bgeu" } },
	{ lift_bccz, { "beqz", "bnez" } },
	{ lift_bcfp, { "bceqz", "bcnez" } },
	{ lift_b, { "b" } },
	{ lift_bl, { "bl" } },
	{ lift_jirl, { "jirl" } },
	{ lift_syscall, { "syscall" } },
	{ lift_break, { "break" } },
	{ lift_ertn, { "ertn" } },
	{ lift_fload, { "fld.s", "fld.d", "fldx.s", "fldx.d", "fldgt.s", "fldgt.d", "fldle.s", "fldle.d" } },
	{ lift_fstore, { "fst.s", "fst.d", "fstx.s", "fstx.d", "fstgt.s", "fstgt.d", "fstle.s", "fstle.d" } },
	{ lift_farith, { "fadd.s", "fadd.d", "fsub.s", "fsub.d", "fmul.s", "fmul.d", "fdiv.s", "fdiv.d" } },
	{ lift_fma, { "fmadd.s", "fmadd.d", "fmsub.s", "fmsub.d", "fnmadd.s", "fnmadd.d", "fnmsub.s", "fnmsub.d" } },
	{ lift_funary, { "fabs.s", "fabs.d", "fneg.s", "fneg.d", "fsqrt.s", "fsqrt.d", "fmov.s", "fmov.d",
	                                "frecip.s", "frecip.d", "frsqrt.s", "frsqrt.d", "frint.s", "frint.d" } },
	{ lift_fmoves, { "movgr2fr.w", "movgr2fr.d", "movgr2frh.w", "movfr2gr.s", "movfr2gr.d",
	                                "movfrh2gr.s", "movgr2fcsr", "movfcsr2gr", "movfr2cf", "movcf2fr",
	                                "movgr2cf", "movcf2gr" } },
	{ lift_fconv, { "fcvt.s.d", "fcvt.d.s", "ffint.s.w", "ffint.s.l", "ffint.d.w", "ffint.d.l" } },
	{ lift_fsel, { "fsel" } },
	{ lift_vload, { "vld", "vldx", "xvld", "xvldx" } },
	{ lift_vstore, { "vst", "vstx", "xvst", "xvstx" } },
	{ lift_vrepli, { "vrepli.b", "vrepli.h", "vrepli.w", "vrepli.d",
	                                "xvrepli.b", "xvrepli.h", "xvrepli.w", "xvrepli.d" } },
};

static lift_fn pick_lifter(std::string_view name)
{
	if (match_ftint(name))
		return lift_ftint;
	if (match_fcmp(name))
		return lift_fcmp;
	for (const auto &l : LIFTERS)
		if (std::find(l.names.begin(), l.names.end(), name) != l.names.end())
			return l.fn;
	return lift_intrinsic;
}

bool la_lift_init()
{
	g_sig.clear();
	g_intr.clear();
	g_lifters.clear();
	for (unsigned i = 0; i < la_opcode_count; i++) {
		g_lifters.push_back(pick_lifter(la_opcodes[i].name));
		op_sig sig = signature(i);

		std::string name = std::string("__") + la_opcodes[i].name;
		std::replace(name.begin(), name.end(), '.', '_');

		size_t idx = 0;
		while (idx < g_intr.size() && g_intr[idx].name != name)
			idx++;
		if (idx == g_intr.size()) {
			intrinsic_info info;
			info.name = std::move(name);
			for (const uint8_t k : sig.in)
				info.in_size.push_back(sig.size[k]);
			for (const uint8_t k : sig.out)
				info.out_size.push_back(sig.size[k]);
			g_intr.push_back(std::move(info));
		}
		sig.intrinsic = static_cast<uint16_t>(idx);
		g_sig.push_back(std::move(sig));
	}
	return true;
}

void la_lift(BNArchitecture *arch, const la_insn &insn, BNLowLevelILFunction *il)
{
	IL wrapped{il};
	g_lifters[insn.index](arch, Insn(insn), wrapped);
}

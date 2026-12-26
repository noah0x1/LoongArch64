#include <optional>

#include "la64.hpp"

std::vector<la_spec> la_specs;
std::vector<la_opinfo> la_info;
std::array<uint32_t, LA_NBUCKETS + 1> la_bucket_start;
std::vector<uint16_t> la_bucket_list;

static std::vector<std::string_view> spec_strings;

static constexpr const char *GPR[32] = {
	"$zero", "$ra", "$tp", "$sp",
	"$a0", "$a1", "$a2", "$a3", "$a4", "$a5", "$a6", "$a7",
	"$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8",
	"$r21", "$fp",
	"$s0", "$s1", "$s2", "$s3", "$s4", "$s5", "$s6", "$s7", "$s8",
};
static constexpr const char *FPR[32] = {
	"$fa0", "$fa1", "$fa2", "$fa3", "$fa4", "$fa5", "$fa6", "$fa7",
	"$ft0", "$ft1", "$ft2", "$ft3", "$ft4", "$ft5", "$ft6", "$ft7",
	"$ft8", "$ft9", "$ft10", "$ft11", "$ft12", "$ft13", "$ft14", "$ft15",
	"$fs0", "$fs1", "$fs2", "$fs3", "$fs4", "$fs5", "$fs6", "$fs7",
};
static std::array<std::string, 32> RN, FN, VR, XR;
static bool g_numeric;  // $r4 instead of $a0
static std::array<std::string, 8> FCC;
static std::array<std::string, 4> FCSR, SCR;

template <size_t N>
static void numbered(std::array<std::string, N> &names, const char *prefix)
{
	for (size_t i = 0; i < N; i++)
		names[i] = prefix + std::to_string(i);
}

const char *la_reg_name(unsigned type, uint64_t v)
{
	switch (type) {
	case LA_T_GPR:  return v >= 32 ? "?" : g_numeric ? RN[v].c_str() : GPR[v];
	case LA_T_FPR:  return v >= 32 ? "?" : g_numeric ? FN[v].c_str() : FPR[v];
	case LA_T_VR:   return v < 32 ? VR[v].c_str() : "?";
	case LA_T_XR:   return v < 32 ? XR[v].c_str() : "?";
	case LA_T_FCC:  return v < 8 ? FCC[v].c_str() : "?";
	case LA_T_FCSR: return v < 4 ? FCSR[v].c_str() : "?";
	case LA_T_SCR:  return v < 4 ? SCR[v].c_str() : "?";
	default:        return nullptr;
	}
}

static la_spec make_spec(uint8_t kind, uint8_t type, unsigned pos, unsigned width, unsigned shift = 0,
                         unsigned add = 0, bool pcrel = false, uint8_t slot = LA_S_NONE)
{
	la_spec s;
	s.kind = kind;
	s.type = type;
	s.pos = static_cast<uint8_t>(pos);
	s.width = static_cast<uint8_t>(width);
	s.shift = static_cast<uint8_t>(shift);
	s.add = static_cast<uint8_t>(add);
	s.pcrel = pcrel;
	s.slot = slot;
	return s;
}

static bool parse_uint(std::string_view &s, unsigned &out)
{
	size_t n = 0;
	unsigned v = 0;
	while (n < s.size() && s[n] >= '0' && s[n] <= '9')
		v = v * 10 + static_cast<unsigned>(s[n++] - '0');
	s.remove_prefix(n);
	out = v;
	return n != 0;
}

static bool eat(std::string_view &s, std::string_view token)
{
	if (s.substr(0, token.size()) != token)
		return false;
	s.remove_prefix(token.size());
	return true;
}

static std::optional<la_spec> parse_spec(std::string_view s)
{
	constexpr std::string_view files = "rfvx", fields = "djka";
	if (s.size() == 2 && files.find(s[0]) != files.npos && fields.find(s[1]) != fields.npos) {
		constexpr uint8_t type[] = {LA_T_GPR, LA_T_FPR, LA_T_VR, LA_T_XR};
		const size_t t = files.find(s[0]), f = fields.find(s[1]);
		return make_spec(LA_K_UFIELD, type[t], static_cast<unsigned>(f * 5), 5, 0, 0, false,
		                 static_cast<uint8_t>(LA_S_RD + t * 4 + f));
	}

	static constexpr struct { std::string_view name; uint8_t type, pos, width, slot; } named[] = {
		{"cd", LA_T_FCC, 0, 3, LA_S_CD},        {"cj", LA_T_FCC, 5, 3, LA_S_CJ},
		{"ca", LA_T_FCC, 15, 3, LA_S_CA},
		{"fcsrd", LA_T_FCSR, 0, 2, LA_S_FCSRD}, {"fcsrj", LA_T_FCSR, 5, 2, LA_S_FCSRJ},
		{"scrd", LA_T_SCR, 0, 2, LA_S_SCRD},    {"scrj", LA_T_SCR, 5, 2, LA_S_SCRJ},
	};
	for (const auto &n : named)
		if (s == n.name)
			return make_spec(LA_K_UFIELD, n.type, n.pos, n.width, 0, 0, false, n.slot);

	if (s == "off16")
		return make_spec(LA_K_SFIELD, LA_T_ADDR, 10, 16, 2, 0, true);
	if (s == "off21")
		return make_spec(LA_K_SPLIT21, LA_T_ADDR, 0, 0, 2, 0, true);
	if (s == "off26")
		return make_spec(LA_K_SPLIT26, LA_T_ADDR, 0, 0, 2, 0, true);
	if (s == "sx21<<2")
		return make_spec(LA_K_SPLIT21, LA_T_IMM, 0, 0, 2);

	const bool is_signed = s.substr(0, 2) == "si";
	if (!eat(s, "si") && !eat(s, "ui"))
		return std::nullopt;
	unsigned width, pos = 10, shift = 0, add = 0;
	if (!parse_uint(s, width))
		return std::nullopt;
	if (eat(s, "@") && !parse_uint(s, pos))
		return std::nullopt;
	if (eat(s, "<<") && !parse_uint(s, shift))
		return std::nullopt;
	if (eat(s, "+") && !parse_uint(s, add))
		return std::nullopt;
	if (!s.empty() || width == 0 || width > 32 || pos + width > 32 || shift > 63 || add > 255)
		return std::nullopt;
	return make_spec(is_signed ? LA_K_SFIELD : LA_K_UFIELD, is_signed ? LA_T_IMM : LA_T_UIMM, pos, width, shift, add);
}

static int spec_index(std::string_view s)
{
	for (size_t i = 0; i < spec_strings.size(); i++)
		if (spec_strings[i] == s)
			return static_cast<int>(i);
	const auto spec = parse_spec(s);
	if (!spec || la_specs.size() > UINT8_MAX)
		return -1;
	spec_strings.push_back(s);
	la_specs.push_back(*spec);
	return static_cast<int>(la_specs.size() - 1);
}

bool la_init(bool numeric_registers)
{
	g_numeric = numeric_registers;
	numbered(RN, "$r");
	numbered(FN, "$f");
	numbered(VR, "$vr");
	numbered(XR, "$xr");
	numbered(FCC, "$fcc");
	numbered(FCSR, "$fcsr");
	numbered(SCR, "$scr");

	const unsigned n = la_opcode_count;
	la_info.assign(n, {});
	for (unsigned i = 0; i < n; i++) {
		std::string_view s = la_opcodes[i].specs;
		while (!s.empty()) {
			const std::string_view one = s.substr(0, s.find(','));
			s.remove_prefix(one.size() < s.size() ? one.size() + 1 : one.size());
			if (one.empty())
				continue;
			const int idx = spec_index(one);
			if (idx < 0 || la_info[i].nops >= LA_MAX_OPS)
				return false;
			la_info[i].spec[la_info[i].nops++] = static_cast<uint8_t>(idx);
		}
	}

	la_bucket_list.clear();
	for (uint32_t b = 0; b < LA_NBUCKETS; b++) {
		la_bucket_start[b] = static_cast<uint32_t>(la_bucket_list.size());
		for (unsigned i = 0; i < n; i++)
			if ((((b << 20) ^ la_opcodes[i].match) & la_opcodes[i].mask & 0xfff00000u) == 0)
				la_bucket_list.push_back(static_cast<uint16_t>(i));
	}
	la_bucket_start[LA_NBUCKETS] = static_cast<uint32_t>(la_bucket_list.size());
	return true;
}

const char *la_name(const la_insn &insn) { return la_opcodes[insn.index].name; }

const char *la_alias(const la_insn &insn, std::array<la_operand, LA_MAX_OPS> &ops, unsigned &nops)
{
	const std::string_view n = la_name(insn);
	const auto &o = insn.ops;

	if (n == "andi" && insn.word == 0x03400000u) {
		nops = 0;
		return "nop";
	}
	if (n == "or" && o[2].value == 0) {
		ops[0] = o[0];
		ops[1] = o[1];
		nops = 2;
		return "move";
	}
	if ((n == "addi.w" || n == "addi.d" || n == "ori") && o[1].value == 0) {
		ops[0] = o[0];
		ops[1] = o[2];
		nops = 2;
		return n == "addi.d" ? "li.d" : "li.w";
	}
	if (n == "jirl" && o[0].value == 0 && o[2].value == 0) {
		if (o[1].value == 1) {
			nops = 0;
			return "ret";
		}
		ops[0] = o[1];
		nops = 1;
		return "jr";
	}
	if (n == "blt" || n == "bge") {
		const bool blt = n == "blt";
		if (o[1].value == 0) {
			ops[0] = o[0];
			ops[1] = o[2];
			nops = 2;
			return blt ? "bltz" : "bgez";
		}
		if (o[0].value == 0) {
			ops[0] = o[1];
			ops[1] = o[2];
			nops = 2;
			return blt ? "bgtz" : "blez";
		}
	}
	ops = o;
	nops = insn.nops;
	return la_name(insn);
}

uint64_t la_pcrel_value(const la_insn &insn)
{
	const std::string_view n = la_name(insn);
	const la_pcrel_kind kind = n == "pcaddi"    ? la_pcrel_kind::pcaddi
	                         : n == "pcaddu12i" ? la_pcrel_kind::pcaddu12i
	                         : n == "pcaddu18i" ? la_pcrel_kind::pcaddu18i
	                                            : la_pcrel_kind::pcalau12i;
	return la_pcrel(insn.addr, insn.ops[1].value, kind);
}

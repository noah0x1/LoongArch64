#include <map>
#include <optional>

#include "la64_bn.hpp"

constexpr uint32_t R_LARCH_JUMP_SLOT = 5;
constexpr size_t RELA_SIZE = 24, SYM_SIZE = 24;

static uint32_t le32(const uint8_t *p)
{
	return p[0] | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
}
static uint64_t le64(const uint8_t *p) { return le32(p) | uint64_t{le32(p + 4)} << 32; }

struct range {
	uint64_t start, end;
};

static std::optional<range> section_range(BNBinaryView *view, const char *name)
{
	BNSection *s = BNGetSectionByName(view, name);
	if (!s)
		return std::nullopt;
	const uint64_t start = BNSectionGetStart(s);
	const range r{start, start + BNSectionGetLength(s)};
	BNFreeSection(s);
	return r;
}

static std::string read_cstr(BNBinaryView *view, uint64_t addr)
{
	char buf[257];
	buf[BNReadViewData(view, buf, addr, sizeof(buf) - 1)] = '\0';
	return buf;
}

// GOT slot of a "pcaddu12i $r, hi; ld.d $x, $r, lo" stub
static std::optional<uint64_t> stub_got_slot(BNBinaryView *view, uint64_t addr)
{
	uint8_t code[8];
	const size_t n = BNReadViewData(view, code, addr, sizeof(code));
	la_insn a, b;
	if (n < sizeof(code) || !la_decode(code, 4, addr, a) || !la_decode(code + 4, 4, addr + 4, b))
		return std::nullopt;
	if (std::string_view(la_name(a)) != "pcaddu12i" || std::string_view(la_name(b)) != "ld.d")
		return std::nullopt;
	if (b.ops[1].value != a.ops[0].value)
		return std::nullopt;
	return la_pcrel_value(a) + static_cast<uint64_t>(b.ops[2].value);
}

static std::map<uint64_t, std::string> jump_slot_names(BNBinaryView *view, range rela, range dynsym, range dynstr)
{
	std::vector<uint8_t> data(rela.end - rela.start);
	data.resize(BNReadViewData(view, data.data(), rela.start, data.size()));

	std::map<uint64_t, std::string> names;
	for (size_t off = 0; off + RELA_SIZE <= data.size(); off += RELA_SIZE) {
		const uint64_t slot = le64(&data[off]), info = le64(&data[off + 8]);
		if ((info & 0xffffffffu) != R_LARCH_JUMP_SLOT)
			continue;
		uint8_t st_name[4];
		if (BNReadViewData(view, st_name, dynsym.start + SYM_SIZE * (info >> 32), sizeof(st_name)) < sizeof(st_name))
			continue;
		std::string name = read_cstr(view, dynstr.start + le32(st_name));
		if (!name.empty())
			names[slot] = std::move(name);
	}
	return names;
}

size_t la_name_plt_stubs(BNBinaryView *view)
{
	const auto plt = section_range(view, ".plt"), rela = section_range(view, ".rela.plt");
	const auto dynsym = section_range(view, ".dynsym"), dynstr = section_range(view, ".dynstr");
	if (!plt || !rela || !dynsym || !dynstr)
		return 0;
	const auto names = jump_slot_names(view, *rela, *dynsym, *dynstr);

	const bool types = la_setting(LA_SET_LIBC_TYPES, view);
	size_t count = 0;
	BNPlatform *platform = BNGetDefaultPlatform(view);
	for (uint64_t addr = plt->start; addr + 15 < plt->end; addr += 4) {
		const auto slot = stub_got_slot(view, addr);
		const auto it = slot ? names.find(*slot) : names.end();
		if (it == names.end())
			continue;
		const char *name = it->second.c_str();

		BNSymbol *sym = BNCreateSymbol(ImportAddressSymbol, name, name, name, *slot, NoBinding, nullptr, 0);
		BNDefineAutoSymbol(view, sym);
		BNFreeSymbol(sym);
		sym = BNCreateSymbol(ImportedFunctionSymbol, name, name, name, addr, NoBinding, nullptr, 0);
		BNDefineAutoSymbol(view, sym);
		if (platform) {
			if (BNFunction *func = BNAddFunctionForAnalysis(view, platform, addr, false, nullptr)) {
				if (BNType *type = types ? la_libc_type(view, platform, name) : nullptr) {
					BNApplyImportedTypes(func, sym, type);
					BNFreeType(type);
				}
				BNFreeFunction(func);
			}
		}
		BNFreeSymbol(sym);
		count++;
	}
	if (platform)
		BNFreePlatform(platform);
	return count;
}

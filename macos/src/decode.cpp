#include "la64.hpp"

// C++ replacement for the x86-64 assembly in src/decode.S. Shifts go through
// uint64_t, so nothing here depends on the host CPU.

int64_t la_sext(uint64_t value, unsigned bits)
{
	const unsigned shift = 64 - bits;
	return static_cast<int64_t>(value << shift) >> shift;
}

int64_t la_split21(uint32_t w) { return la_sext((w & 0x1f) << 16 | (w >> 10 & 0xffff), 21); }
int64_t la_split26(uint32_t w) { return la_sext((w & 0x3ff) << 16 | (w >> 10 & 0xffff), 26); }

int la_lookup(uint32_t word)
{
	const uint32_t bucket = word >> 20;
	for (uint32_t i = la_bucket_start[bucket]; i < la_bucket_start[bucket + 1]; i++) {
		const la_opcode &op = la_opcodes[la_bucket_list[i]];
		if ((word & op.mask) == op.match)
			return la_bucket_list[i];
	}
	return -1;
}

int64_t la_extract(uint32_t word, uint64_t addr, const la_spec &spec)
{
	uint64_t v;
	switch (spec.kind) {
	case LA_K_SPLIT21:
		v = static_cast<uint64_t>(la_split21(word));
		break;
	case LA_K_SPLIT26:
		v = static_cast<uint64_t>(la_split26(word));
		break;
	default:
		v = static_cast<uint64_t>(word) >> spec.pos & ((uint64_t{1} << spec.width) - 1);
		if (spec.kind == LA_K_SFIELD)
			v = static_cast<uint64_t>(la_sext(v, spec.width));
	}
	v = (v << spec.shift) + spec.add;
	if (spec.pcrel)
		v += addr;
	return static_cast<int64_t>(v);
}

bool la_decode(const uint8_t *data, size_t len, uint64_t addr, la_insn &out)
{
	if (len < 4)
		return false;
	const uint32_t word = data[0] | uint32_t{data[1]} << 8 | uint32_t{data[2]} << 16 | uint32_t{data[3]} << 24;
	const int index = la_lookup(word);
	if (index < 0)
		return false;

	const la_opinfo &info = la_info[static_cast<size_t>(index)];
	out.addr = addr;
	out.word = word;
	out.index = static_cast<uint16_t>(index);
	out.nops = info.nops;
	for (unsigned i = 0; i < info.nops; i++) {
		const la_spec &spec = la_specs[info.spec[i]];
		out.ops[i] = {la_extract(word, addr, spec), spec.type, spec.slot};
	}
	return true;
}

uint64_t la_pcrel(uint64_t pc, int64_t imm, la_pcrel_kind kind)
{
	const uint64_t v = static_cast<uint64_t>(imm);
	switch (kind) {
	case la_pcrel_kind::pcaddi:    return pc + (v << 2);
	case la_pcrel_kind::pcaddu12i: return pc + (v << 12);
	case la_pcrel_kind::pcaddu18i: return pc + (v << 18);
	case la_pcrel_kind::pcalau12i: return (pc + (v << 12)) & ~uint64_t{0xfff};
	}
	return pc;
}

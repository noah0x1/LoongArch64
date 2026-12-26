// Prints random encodings of every opcode, one per line: word, name, operands.
// Needs no Binary Ninja. compare_llvm.py checks the output against LLVM.
#include <cinttypes>
#include <cstdio>
#include <random>

#include "la64.hpp"

int main()
{
	if (!la_init()) {
		std::fputs("could not build opcode tables\n", stderr);
		return 1;
	}
	std::mt19937 rng(1);  // fixed seed, so every run tests the same words
	for (unsigned i = 0; i < la_opcode_count; i++) {
		const la_opcode &op = la_opcodes[i];
		for (int round = 0; round < 8; round++) {
			const uint32_t fields = round == 0 ? 0 : round == 1 ? ~0u : static_cast<uint32_t>(rng());
			const uint32_t w = (op.match & op.mask) | (fields & ~op.mask);
			const uint8_t bytes[4] = {static_cast<uint8_t>(w), static_cast<uint8_t>(w >> 8),
			                          static_cast<uint8_t>(w >> 16), static_cast<uint8_t>(w >> 24)};
			la_insn insn;
			if (!la_decode(bytes, sizeof(bytes), 0, insn)) {
				std::printf("%08x\t?\t\n", w);
				continue;
			}
			std::printf("%08x\t%s\t", w, la_name(insn));
			for (unsigned k = 0; k < insn.nops; k++) {
				const char *reg = la_reg_name(insn.ops[k].type, static_cast<uint64_t>(insn.ops[k].value));
				if (reg)
					std::printf("%s%s", k ? "," : "", reg);
				else
					std::printf("%s%" PRId64, k ? "," : "", insn.ops[k].value);
			}
			std::putchar('\n');
		}
	}
}

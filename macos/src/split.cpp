#include <optional>

#include "la64_bn.hpp"

// Issue #1: "bne $a0, $t0, 0x120000b9c  {sub_120000b50}"
//
// If analysis places a function right behind a conditional branch, Binary Ninja
// treats the fall-through as a tail call: it cuts the real function in two and
// prints the second half in {}. Code behind a conditional branch belongs to the
// same function, so such a function is removed again, unless something calls it
// or takes its address.

static std::optional<la_insn> insn_at(BNBinaryView *view, uint64_t addr)
{
	uint8_t code[4];
	la_insn insn;
	if (BNReadViewData(view, code, addr, sizeof(code)) != sizeof(code) || !la_decode(code, sizeof(code), addr, insn))
		return std::nullopt;
	return insn;
}

static bool is_la64_function(BNFunction *func)
{
	BNArchitecture *arch = BNGetFunctionArchitecture(func);
	char *name = BNGetArchitectureName(arch);
	const bool ok = name && std::string_view(name) == LA_ARCH_NAME;
	BNFreeString(name);
	return ok;
}

static bool has_real_name(BNBinaryView *view, uint64_t addr)
{
	BNSymbol *sym = BNGetSymbolByAddress(view, addr, nullptr);
	if (!sym)
		return false;
	char *name = BNGetSymbolRawName(sym);
	const bool real = name && std::string_view(name).substr(0, 4) != "sub_";
	BNFreeString(name);
	BNFreeSymbol(sym);
	return real;
}

// Plain jumps don't count: inside the real function they are loops and gotos
static bool is_referenced(BNBinaryView *view, uint64_t addr)
{
	size_t count = 0;
	uint64_t *data = BNGetDataReferences(view, addr, &count, false, 0);
	BNFreeDataReferences(data);
	if (count)
		return true;

	bool referenced = false;
	BNReferenceSource *refs = BNGetCodeReferences(view, addr, &count, false, 0);
	for (size_t i = 0; i < count && !referenced; i++) {
		const auto insn = insn_at(view, refs[i].addr);
		const la_branch kind = insn ? la_branch_kind(*insn) : la_branch::none;
		referenced = kind != la_branch::cond && kind != la_branch::b;
	}
	BNFreeCodeReferences(refs, count);
	return referenced;
}

// The function that ends with the instruction at addr gets the code back
static bool reanalyze_owner(BNBinaryView *view, uint64_t addr, uint64_t split_start)
{
	bool found = false;
	size_t count = 0;
	BNFunction **owners = BNGetAnalysisFunctionsContainingAddress(view, addr, &count);
	for (size_t i = 0; i < count; i++) {
		if (BNGetFunctionStart(owners[i]) == split_start)
			continue;
		BNMarkUpdatesRequired(owners[i], FullAutoFunctionUpdate);
		found = true;
	}
	BNFreeFunctionList(owners, count);
	return found;
}

size_t la_merge_split_functions(BNBinaryView *view, bool user)
{
	size_t merged = 0, count = 0;
	BNFunction **funcs = BNGetAnalysisFunctionList(view, &count);
	for (size_t i = 0; i < count; i++) {
		BNFunction *func = funcs[i];
		const uint64_t start = BNGetFunctionStart(func);
		if (!is_la64_function(func))
			continue;
		if (!user && (!BNWasFunctionAutomaticallyDiscovered(func) || BNFunctionHasUserAnnotations(func)))
			continue;
		const auto before = insn_at(view, start - 4);
		if (!before || la_branch_kind(*before) != la_branch::cond)
			continue;
		if (has_real_name(view, start) || is_referenced(view, start) || !reanalyze_owner(view, start - 4, start))
			continue;

		if (user)
			BNRemoveUserFunction(view, func);
		else
			BNRemoveAnalysisFunction(view, func, true);
		merged++;
	}
	BNFreeFunctionList(funcs, count);
	if (merged)
		BNUpdateAnalysis(view);
	return merged;
}

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "la64_bn.hpp"

#if BN_CURRENT_CORE_ABI_VERSION != 147 && BN_CURRENT_CORE_ABI_VERSION != 164 && \
    BN_CURRENT_CORE_ABI_VERSION != 187 && !defined(LA_ALLOW_UNTESTED_API)
#error "Untested binaryninjacore.h version: check BNCustomArchitecture/BNCustomCallingConvention for new fields, then build with -DLA_ALLOW_UNTESTED_API"
#endif

constexpr size_t MNEMONIC_WIDTH = 12;

static BNArchitecture *g_arch;

static std::vector<la_branch> g_kind;   // per opcode: how it changes control flow
static std::vector<bool> g_pcrel;       // per opcode: loads a PC-relative address

static std::array<std::string, LA_REG_COUNT> g_reg_name;
static std::array<BNRegisterInfo, LA_REG_COUNT> g_reg_info;
static std::array<BNType *, 33> g_int_type;

la_branch la_branch_kind(const la_insn &insn) { return g_kind[insn.index]; }

static void def_reg(uint32_t id, std::string name, uint32_t full, size_t size)
{
	g_reg_name[id] = std::move(name);
	g_reg_info[id].fullWidthRegister = full;
	g_reg_info[id].offset = 0;
	g_reg_info[id].size = size;
	g_reg_info[id].extend = NoExtend;
}

static la_branch classify(std::string_view n)
{
	for (const std::string_view c : {"beq", "bne", "blt", "bge", "bltu", "bgeu", "beqz", "bnez", "bceqz", "bcnez"})
		if (n == c)
			return la_branch::cond;
	return n == "b"     ? la_branch::b
	     : n == "bl"    ? la_branch::bl
	     : n == "jirl"  ? la_branch::jirl
	     : n == "break" ? la_branch::brk
	     : n == "ertn"  ? la_branch::ertn
	                    : la_branch::none;
}

static void init_tables()
{
	for (uint32_t i = 0; i < 32; i++)
		def_reg(LA_REG_GPR(i), la_reg_name(LA_T_GPR, i), LA_REG_GPR(i), 8);
	for (uint32_t i = 0; i < 32; i++) {
		const uint32_t xr = LA_REG_XR(i);
		const std::string fpr = la_reg_name(LA_T_FPR, i);
		def_reg(xr, la_reg_name(LA_T_XR, i), xr, 32);
		def_reg(LA_REG_VR(i), la_reg_name(LA_T_VR, i), xr, 16);
		def_reg(LA_REG_FPR(i), fpr, xr, 8);
		def_reg(LA_REG_FPRS(i), fpr + "_s", xr, 4);
	}
	for (uint32_t i = 0; i < 8; i++)
		def_reg(LA_REG_FCC(i), la_reg_name(LA_T_FCC, i), LA_REG_FCC(i), 1);
	for (uint32_t i = 0; i < 4; i++) {
		def_reg(LA_REG_FCSR(i), la_reg_name(LA_T_FCSR, i), LA_REG_FCSR(i), 4);
		def_reg(LA_REG_SCR(i), la_reg_name(LA_T_SCR, i), LA_REG_SCR(i), 8);
	}
	def_reg(LA_REG_EFLAGS, "eflags", LA_REG_EFLAGS, 4);
	def_reg(LA_REG_FTOP, "ftop", LA_REG_FTOP, 4);
	def_reg(LA_REG_PC, "$pc", LA_REG_PC, 8);

	g_kind.clear();
	g_pcrel.clear();
	for (unsigned i = 0; i < la_opcode_count; i++) {
		const std::string_view n = la_opcodes[i].name;
		g_kind.push_back(classify(n));
		g_pcrel.push_back(n == "pcaddi" || n == "pcaddu12i" || n == "pcaddu18i" || n == "pcalau12i");
	}
}

static void arch_init(void *, BNArchitecture *obj) { g_arch = obj; }
static BNEndianness get_endianness(void *) { return LittleEndian; }
static size_t get_address_size(void *) { return 8; }
static size_t get_default_integer_size(void *) { return 4; }
static size_t get_instruction_alignment(void *) { return 4; }
static size_t get_max_instruction_length(void *) { return 4; }
static size_t get_opcode_display_length(void *) { return 4; }
static BNArchitecture *get_associated_arch(void *, uint64_t *) { return g_arch; }

static void add_branch(BNInstructionInfo *r, BNBranchType type, uint64_t target)
{
	if (r->branchCount >= BN_MAX_INSTRUCTION_BRANCHES)
		return;
	r->branchType[r->branchCount] = type;
	r->branchTarget[r->branchCount] = target;
	r->branchArch[r->branchCount] = nullptr;
	r->branchCount++;
}

static bool get_instruction_info(void *, const uint8_t *data, uint64_t addr, size_t maxLen,
                                 BNInstructionInfo *result)
{
	la_insn insn;
	if (!la_decode(data, maxLen, addr, insn))
		return false;
	result->length = 4;
	result->branchCount = 0;
	result->archTransitionByTargetAddr = false;
	result->delaySlots = 0;

	const auto &ops = insn.ops;
	switch (g_kind[insn.index]) {
	case la_branch::cond:
		add_branch(result, TrueBranch, (uint64_t)ops[insn.nops - 1].value);
		add_branch(result, FalseBranch, addr + 4);
		break;
	case la_branch::b:
		add_branch(result, UnconditionalBranch, (uint64_t)ops[0].value);
		break;
	case la_branch::bl:
		add_branch(result, CallDestination, (uint64_t)ops[0].value);
		break;
	case la_branch::jirl: {
		int64_t rd = ops[0].value, rj = ops[1].value, off = ops[2].value;
		if (rd == 0 && rj == 1 && off == 0)
			add_branch(result, FunctionReturn, 0);
		else if (rd != 1)  // rd == $ra is an indirect call
			add_branch(result, IndirectBranch, 0);
		break;
	}
	case la_branch::brk:
		if (ops[0].value == 0 || ops[0].value == 6 || ops[0].value == 7)
			add_branch(result, ExceptionBranch, 0);
		break;
	case la_branch::ertn:
		add_branch(result, FunctionReturn, 0);
		break;
	case la_branch::none:
		break;
	}
	return true;
}

static BNInstructionTextToken make_token(BNInstructionTextTokenType type, const std::string &text, uint64_t value)
{
	BNInstructionTextToken t{};
	t.type = type;
	t.text = BNAllocString(text.c_str());
	t.value = value;
	t.width = text.size();
	t.operand = 0xffffffff;
	t.context = NoTokenContext;
	t.confidence = BN_FULL_CONFIDENCE;
	t.exprIndex = BN_INVALID_EXPR;
	return t;
}

static std::string hex(uint64_t v)
{
	char buf[24];
	snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(v));
	return buf;
}

static std::string imm_text(unsigned type, int64_t v, la_number_format format)
{
	const uint64_t u = static_cast<uint64_t>(v);
	if (format == la_number_format::decimal)
		return std::to_string(v);
	if (type == LA_T_UIMM)
		return hex(u);
	if (format == la_number_format::automatic && v > -4096 && v < 4096)
		return std::to_string(v);
	return v < 0 ? "-" + hex(0 - u) : hex(u);
}

static bool get_instruction_text(void *, const uint8_t *data, uint64_t addr, size_t *len,
                                 BNInstructionTextToken **result, size_t *count)
{
	la_insn insn;
	if (!la_decode(data, *len, addr, insn))
		return false;

	std::array<la_operand, LA_MAX_OPS> ops;
	unsigned nops;
	const la_display display = la_display_settings();
	std::string name;
	if (display.aliases) {
		name = la_alias(insn, ops, nops);
	} else {
		name = la_name(insn);
		ops = insn.ops;
		nops = insn.nops;
	}

	std::vector<BNInstructionTextToken> tokens;
	tokens.push_back(make_token(InstructionToken, name, 0));
	if (nops) {
		const size_t pad = name.size() < MNEMONIC_WIDTH ? MNEMONIC_WIDTH - name.size() : 1;
		tokens.push_back(make_token(TextToken, std::string(pad, ' '), 0));
	}
	for (unsigned i = 0; i < nops; i++) {
		const la_operand &o = ops[i];
		const uint64_t value = static_cast<uint64_t>(o.value);
		if (i)
			tokens.push_back(make_token(OperandSeparatorToken, ", ", 0));
		if (const char *reg = la_reg_name(o.type, value))
			tokens.push_back(make_token(RegisterToken, reg, 0));
		else if (o.type == LA_T_ADDR)
			tokens.push_back(make_token(PossibleAddressToken, hex(value), value));
		else
			tokens.push_back(make_token(IntegerToken, imm_text(o.type, o.value, display.numbers), value));
	}
	if (g_pcrel[insn.index] && display.pcrel_targets) {
		const uint64_t value = la_pcrel_value(insn);
		tokens.push_back(make_token(TextToken, "  # ", 0));
		tokens.push_back(make_token(PossibleAddressToken, hex(value), value));
	}
	*len = 4;
	*count = tokens.size();
	*result = new BNInstructionTextToken[tokens.size()];
	std::copy(tokens.begin(), tokens.end(), *result);
	return true;
}

static void free_instruction_text(BNInstructionTextToken *tokens, size_t count)
{
	for (size_t i = 0; i < count; i++)
		BNFreeString(tokens[i].text);
	delete[] tokens;
}

#if BN_CURRENT_CORE_ABI_VERSION >= 164
static bool get_instruction_text_with_context(void *ctxt, const uint8_t *data, uint64_t addr, size_t *len,
                                              void *, BNInstructionTextToken **result, size_t *count)
{
	return get_instruction_text(ctxt, data, addr, len, result, count);
}
#endif

static bool get_instruction_low_level_il(void *, const uint8_t *data, uint64_t addr, size_t *len,
                                         BNLowLevelILFunction *il)
{
	la_insn insn;
	if (!la_decode(data, *len, addr, insn))
		return false;
	la_lift(g_arch, insn, il);
	*len = 4;
	return true;
}

static void analyze_basic_blocks(void *, BNFunction *function, BNBasicBlockAnalysisContext *context)
{
	BNArchitectureDefaultAnalyzeBasicBlocks(function, context);
}

#if BN_CURRENT_CORE_ABI_VERSION >= 164
static bool lift_function(void *, BNLowLevelILFunction *function, BNFunctionLifterContext *context)
{
	return BNArchitectureDefaultLiftFunction(function, context);
}

static void free_function_arch_context(void *, void *) { }
#endif

static uint32_t *reg_list(const std::vector<uint32_t> &regs, size_t *count)
{
	uint32_t *out = new uint32_t[regs.size()];
	std::copy(regs.begin(), regs.end(), out);
	*count = regs.size();
	return out;
}

static char *get_register_name(void *, uint32_t reg)
{
	return BNAllocString(reg < LA_REG_COUNT ? g_reg_name[reg].c_str() : "");
}

static uint32_t *get_full_width_registers(void *, size_t *count)
{
	std::vector<uint32_t> regs;
	for (uint32_t i = 0; i < LA_REG_COUNT; i++)
		if (g_reg_info[i].fullWidthRegister == i)
			regs.push_back(i);
	return reg_list(regs, count);
}

static uint32_t *get_all_registers(void *, size_t *count)
{
	std::vector<uint32_t> regs;
	for (uint32_t i = 0; i < LA_REG_COUNT; i++)
		regs.push_back(i);
	return reg_list(regs, count);
}

static void get_register_info(void *, uint32_t reg, BNRegisterInfo *result)
{
	if (reg < LA_REG_COUNT) {
		*result = g_reg_info[reg];
	} else {
		result->fullWidthRegister = 0;
		result->offset = 0;
		result->size = 0;
		result->extend = NoExtend;
	}
}

static uint32_t get_stack_pointer_register(void *) { return LA_REG_SP; }
static uint32_t get_link_register(void *) { return LA_REG_RA; }

static uint32_t *get_global_registers(void *, size_t *count)
{
	return reg_list({LA_REG_TP}, count);
}

static uint32_t *empty_list(void *, size_t *count) { return reg_list({}, count); }
static void free_register_list(void *, uint32_t *regs, size_t) { delete[] regs; }

static char *empty_name(void *, uint32_t) { return BNAllocString(""); }
static BNFlagRole get_flag_role(void *, uint32_t, uint32_t)
{
	return SpecialFlagRole;
}
static uint32_t *get_flags_required_for_flag_condition(void *ctxt, BNLowLevelILFlagCondition,
                                                        uint32_t, size_t *count)
{
	return empty_list(ctxt, count);
}
static uint32_t *get_flags_for_id(void *ctxt, uint32_t, size_t *count) { return empty_list(ctxt, count); }
static BNFlagConditionForSemanticClass *get_flag_conditions_for_group(void *, uint32_t, size_t *count)
{
	*count = 0;
	return new BNFlagConditionForSemanticClass[1]{};
}
static void free_flag_conditions(void *, BNFlagConditionForSemanticClass *c, size_t)
{
	delete[] c;
}
static uint32_t get_semantic_class_for_flag_write_type(void *, uint32_t)
{
	return 0;
}
static size_t get_flag_write_low_level_il(void *, BNLowLevelILOperation op, size_t size, uint32_t,
                                          uint32_t, BNRegisterOrConstant *operands, size_t operand_count,
                                          BNLowLevelILFunction *il)
{
	return BNGetDefaultArchitectureFlagWriteLowLevelIL(g_arch, op, size, SpecialFlagRole, operands, operand_count, il);
}
static size_t get_flag_condition_low_level_il(void *, BNLowLevelILFlagCondition cond, uint32_t sem_class,
                                              BNLowLevelILFunction *il)
{
	return BNGetDefaultArchitectureFlagConditionLowLevelIL(g_arch, cond, sem_class, il);
}
static size_t get_semantic_flag_group_low_level_il(void *, uint32_t, BNLowLevelILFunction *il)
{
	return BNLowLevelILAddExpr(il, LLIL_UNIMPL, 0, 0, 0, 0, 0, 0);
}

static void get_register_stack_info(void *, uint32_t, BNRegisterStackInfo *result)
{
	*result = {};
}

static BNIntrinsicClass get_intrinsic_class(void *, uint32_t)
{
	return GeneralIntrinsicClass;
}

static char *get_intrinsic_name(void *, uint32_t intrinsic)
{
	const char *name = la_intrinsic_name(intrinsic);
	return BNAllocString(name ? name : "");
}

static uint32_t *get_all_intrinsics(void *, size_t *count)
{
	std::vector<uint32_t> ids;
	for (uint32_t i = 0; i < la_intrinsic_count(); i++)
		ids.push_back(i);
	return reg_list(ids, count);
}

static BNNameAndType *get_intrinsic_inputs(void *, uint32_t intrinsic, size_t *count)
{
	const auto &sizes = la_intrinsic_inputs(intrinsic);
	auto *out = new BNNameAndType[sizes.size()]{};
	for (size_t i = 0; i < sizes.size(); i++) {
		out[i].name = BNAllocString("");
		out[i].type = BNNewTypeReference(g_int_type[sizes[i]]);
		out[i].typeConfidence = BN_FULL_CONFIDENCE;
	}
	*count = sizes.size();
	return out;
}

static void free_name_and_type_list(void *, BNNameAndType *nt, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		BNFreeString(nt[i].name);
		BNFreeType(nt[i].type);
	}
	delete[] nt;
}

static BNTypeWithConfidence *get_intrinsic_outputs(void *, uint32_t intrinsic, size_t *count)
{
	const auto &sizes = la_intrinsic_outputs(intrinsic);
	auto *out = new BNTypeWithConfidence[sizes.size()]{};
	for (size_t i = 0; i < sizes.size(); i++) {
		out[i].type = BNNewTypeReference(g_int_type[sizes[i]]);
		out[i].confidence = BN_FULL_CONFIDENCE;
	}
	*count = sizes.size();
	return out;
}

static void free_type_list(void *, BNTypeWithConfidence *types, size_t count)
{
	for (size_t i = 0; i < count; i++)
		BNFreeType(types[i].type);
	delete[] types;
}

static bool can_assemble(void *) { return false; }
static bool assemble(void *, const char *, uint64_t, BNDataBuffer *, char **errors)
{
	*errors = BNAllocString("Architecture does not implement an assembler.\n");
	return false;
}
static bool patch_check(void *, const uint8_t *, uint64_t, size_t)
{
	return false;
}
static bool patch_do(void *, uint8_t *, uint64_t, size_t)
{
	return false;
}
static bool skip_and_return_value(void *, uint8_t *, uint64_t, size_t, uint64_t)
{
	return false;
}

#if BN_CURRENT_CORE_ABI_VERSION >= 187
static size_t get_linear_sweep_initial_alignment(void *) { return 4; }
static uint32_t get_linear_sweep_analysis_capabilities(void *)
{
	return BNLinearSweepCallTargetAnalysis | BNLinearSweepGenericControlFlowAnalysis;
}
#endif

static BNCustomArchitecture callbacks()
{
	BNCustomArchitecture cb{};
	cb.init = arch_init;
	cb.getEndianness = get_endianness;
	cb.getAddressSize = get_address_size;
	cb.getDefaultIntegerSize = get_default_integer_size;
	cb.getInstructionAlignment = get_instruction_alignment;
	cb.getMaxInstructionLength = get_max_instruction_length;
	cb.getOpcodeDisplayLength = get_opcode_display_length;
	cb.getAssociatedArchitectureByAddress = get_associated_arch;
	cb.getInstructionInfo = get_instruction_info;
	cb.getInstructionText = get_instruction_text;
#if BN_CURRENT_CORE_ABI_VERSION >= 164
	cb.getInstructionTextWithContext = get_instruction_text_with_context;
#endif
	cb.freeInstructionText = free_instruction_text;
	cb.getInstructionLowLevelIL = get_instruction_low_level_il;
	cb.analyzeBasicBlocks = analyze_basic_blocks;
#if BN_CURRENT_CORE_ABI_VERSION >= 164
	cb.liftFunction = lift_function;
	cb.freeFunctionArchContext = free_function_arch_context;
#endif
	cb.getRegisterName = get_register_name;
	cb.getFlagName = empty_name;
	cb.getFlagWriteTypeName = empty_name;
	cb.getSemanticFlagClassName = empty_name;
	cb.getSemanticFlagGroupName = empty_name;
	cb.getFullWidthRegisters = get_full_width_registers;
	cb.getAllRegisters = get_all_registers;
	cb.getAllFlags = empty_list;
	cb.getAllFlagWriteTypes = empty_list;
	cb.getAllSemanticFlagClasses = empty_list;
	cb.getAllSemanticFlagGroups = empty_list;
	cb.getFlagRole = get_flag_role;
	cb.getFlagsRequiredForFlagCondition = get_flags_required_for_flag_condition;
	cb.getFlagsRequiredForSemanticFlagGroup = get_flags_for_id;
	cb.getFlagConditionsForSemanticFlagGroup = get_flag_conditions_for_group;
	cb.freeFlagConditionsForSemanticFlagGroup = free_flag_conditions;
	cb.getFlagsWrittenByFlagWriteType = get_flags_for_id;
	cb.getSemanticClassForFlagWriteType = get_semantic_class_for_flag_write_type;
	cb.getFlagWriteLowLevelIL = get_flag_write_low_level_il;
	cb.getFlagConditionLowLevelIL = get_flag_condition_low_level_il;
	cb.getSemanticFlagGroupLowLevelIL = get_semantic_flag_group_low_level_il;
	cb.freeRegisterList = free_register_list;
	cb.getRegisterInfo = get_register_info;
	cb.getStackPointerRegister = get_stack_pointer_register;
	cb.getLinkRegister = get_link_register;
	cb.getGlobalRegisters = get_global_registers;
	cb.getSystemRegisters = empty_list;
	cb.getRegisterStackName = empty_name;
	cb.getAllRegisterStacks = empty_list;
	cb.getRegisterStackInfo = get_register_stack_info;
	cb.getIntrinsicClass = get_intrinsic_class;
	cb.getIntrinsicName = get_intrinsic_name;
	cb.getAllIntrinsics = get_all_intrinsics;
	cb.getIntrinsicInputs = get_intrinsic_inputs;
	cb.freeNameAndTypeList = free_name_and_type_list;
	cb.getIntrinsicOutputs = get_intrinsic_outputs;
	cb.freeTypeList = free_type_list;
	cb.canAssemble = can_assemble;
	cb.assemble = assemble;
	cb.isNeverBranchPatchAvailable = patch_check;
	cb.isAlwaysBranchPatchAvailable = patch_check;
	cb.isInvertBranchPatchAvailable = patch_check;
	cb.isSkipAndReturnZeroPatchAvailable = patch_check;
	cb.isSkipAndReturnValuePatchAvailable = patch_check;
	cb.convertToNop = patch_do;
	cb.alwaysBranch = patch_do;
	cb.invertBranch = patch_do;
	cb.skipAndReturnValue = skip_and_return_value;
#if BN_CURRENT_CORE_ABI_VERSION >= 187
	cb.getLinearSweepInitialAlignment = get_linear_sweep_initial_alignment;
	cb.getLinearSweepAnalysisCapabilities = get_linear_sweep_analysis_capabilities;
#endif
	return cb;
}

BNArchitecture *la_register_architecture()
{
	init_tables();

	BNBoolWithConfidence is_signed{false, BN_FULL_CONFIDENCE};
	for (unsigned i = 0; i < la_intrinsic_count(); i++)
		for (const auto *sizes : {&la_intrinsic_inputs(i), &la_intrinsic_outputs(i)})
			for (const uint8_t size : *sizes)
				if (!g_int_type[size])
					g_int_type[size] = BNCreateIntegerType(size, &is_signed, "");

	BNCustomArchitecture cb = callbacks();
	if (BNArchitecture *arch = BNRegisterArchitecture(LA_ARCH_NAME, &cb))
		g_arch = arch;
	return g_arch;
}

#include "la64_bn.hpp"

constexpr uint32_t EM_LOONGARCH = 258;

static bool is_la64(void *, BNBinaryView *view)
{
	BNArchitecture *arch = BNGetDefaultArchitecture(view);
	if (!arch)
		return false;
	char *name = BNGetArchitectureName(arch);
	const bool ok = name && std::string_view(name) == LA_ARCH_NAME;
	BNFreeString(name);
	return ok;
}

static bool is_elf(BNBinaryView *view)
{
	char *type = BNGetViewType(view);
	const bool ok = type && std::string_view(type) == "ELF";
	BNFreeString(type);
	return ok;
}

static void name_plt(void *ctxt, BNBinaryView *view)
{
	if (!is_la64(ctxt, view) || !is_elf(view))
		return;
	if (const size_t n = la_name_plt_stubs(view))
		BNLogInfo("LoongArch64: named %zu PLT stubs", n);
}

static void view_loaded(void *ctxt, BNBinaryView *view)
{
	if (!is_la64(ctxt, view) || !is_elf(view))
		return;
	if (la_setting(LA_SET_NAME_PLT, view))
		name_plt(ctxt, view);
	if (!la_setting(LA_SET_LIBC_TYPES, view))
		return;
	if (BNPlatform *platform = BNGetDefaultPlatform(view)) {
		la_type_main(view, platform);
		BNFreePlatform(platform);
	}
}

static void merge_split(BNBinaryView *view, bool user)
{
	if (const size_t n = la_merge_split_functions(view, user))
		BNLogInfo("LoongArch64: merged %zu split function(s)", n);
}

static void analysis_done(void *ctxt, BNBinaryView *view)
{
	if (is_la64(ctxt, view) && la_setting(LA_SET_MERGE_SPLIT, view))
		merge_split(view, false);
}

static void merge_split_command(void *, BNBinaryView *view) { merge_split(view, true); }

// Looked up by name, by Binary Ninja itself and by __init__.py
extern "C" BINARYNINJAPLUGIN uint32_t CorePluginABIVersion()
{
	return BN_CURRENT_CORE_ABI_VERSION;
}

extern "C" BINARYNINJAPLUGIN void CorePluginDependencies()
{
	BNAddOptionalPluginDependency("view_elf");
}

static bool g_initialized;

extern "C" BINARYNINJAPLUGIN bool CorePluginInit()
{
	if (g_initialized)
		return true;
	la_register_settings();
	if (!la_init(la_setting(LA_SET_NUMERIC_REGS)) || !la_lift_init()) {
		BNLogError("LoongArch64: could not build opcode tables");
		return false;
	}

	BNArchitecture *arch = la_register_architecture();
	if (!arch) {
		BNLogError("LoongArch64: architecture registration failed");
		return false;
	}

	BNCallingConvention *cc = la_create_default_cc(arch);
	BNCallingConvention *sys = la_create_syscall_cc(arch);
	if (!cc || !sys) {
		BNLogError("LoongArch64: calling convention creation failed");
		return false;
	}
	BNRegisterCallingConvention(arch, cc);
	BNRegisterCallingConvention(arch, sys);

	BNPlatform *standalone = BNGetArchitectureStandalonePlatform(arch);
	if (standalone) {
		BNRegisterPlatformDefaultCallingConvention(standalone, cc);
		BNFreePlatform(standalone);
	}

	BNPlatform *linux_platform = BNCreatePlatform(arch, "linux-loongarch64");
	if (linux_platform) {
		BNRegisterPlatformDefaultCallingConvention(linux_platform, cc);
		BNSetPlatformSystemCallConvention(linux_platform, sys);
		BNRegisterPlatform("linux", linux_platform);
	}

	BNBinaryViewType *elf = BNGetBinaryViewTypeByName("ELF");
	if (elf) {
		BNRegisterArchitectureForViewType(elf, EM_LOONGARCH, LittleEndian, arch);
		if (linux_platform) {
			BNRegisterPlatformForViewType(elf, 0, arch, linux_platform);
			BNRegisterPlatformForViewType(elf, 3, arch, linux_platform);
		}
	} else {
		BNLogError("LoongArch64: ELF registration failed: ELF view type not found");
	}

	BNRegisterPluginCommand("LoongArch64\\Name PLT stubs",
	                        "Name PLT stubs of a dynamically linked LoongArch64 ELF",
	                        name_plt, is_la64, nullptr);
	BNRegisterPluginCommand("LoongArch64\\Merge split functions",
	                        "Merge functions that were wrongly split behind a conditional branch",
	                        merge_split_command, is_la64, nullptr);
	BNRegisterBinaryViewEvent(BinaryViewFinalizationEvent, view_loaded, nullptr);
	BNRegisterBinaryViewEvent(BinaryViewInitialAnalysisCompletionEvent, analysis_done, nullptr);

	BNLogInfo("LoongArch64 architecture loaded (%u opcodes)", la_opcode_count);
	g_initialized = true;
	return true;
}

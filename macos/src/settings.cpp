#include <atomic>
#include <chrono>

#include "la64_bn.hpp"

// Everything registered here shows up in Binary Ninja's own settings view. The
// sidebar panel (macos/panel.py) reads titles and descriptions from here too.

static constexpr struct { const char *key, *properties; } SETTINGS[] = {
	{LA_SET_ALIASES, R"~({
		"title": "Show aliases", "type": "boolean", "default": true,
		"description": "Show common short forms like move, li.w, ret and nop instead of the real instructions or, addi.w, jirl and andi.",
		"ignore": ["SettingsProjectScope", "SettingsResourceScope"]})~"},
	{LA_SET_PCREL, R"~({
		"title": "Show PC-relative targets", "type": "boolean", "default": true,
		"description": "Show the calculated address behind pcaddi, pcaddu12i, pcaddu18i and pcalau12i.",
		"ignore": ["SettingsProjectScope", "SettingsResourceScope"]})~"},
	{LA_SET_IMMEDIATES, R"~({
		"title": "Number format", "type": "string", "default": "auto",
		"enum": ["auto", "hex", "decimal"],
		"enumDescriptions": ["Small signed values in decimal, everything else in hex.", "Always hex.", "Always decimal."],
		"description": "How numbers in the disassembly are written. Addresses are always hex.",
		"ignore": ["SettingsProjectScope", "SettingsResourceScope"]})~"},
	{LA_SET_NUMERIC_REGS, R"~({
		"title": "Numeric register names (needs restart)", "type": "boolean", "default": false, "requiresRestart": true,
		"description": "Show $r4 and $f0 instead of $a0 and $fa0. Needs a restart of Binary Ninja.",
		"ignore": ["SettingsProjectScope", "SettingsResourceScope"]})~"},
	{LA_SET_HIDE_BARRIERS, R"~({
		"title": "Hide memory barriers", "type": "boolean", "default": false,
		"description": "Leave dbar and ibar out of the decompiled code. They stay visible in the disassembly.",
		"ignore": ["SettingsProjectScope", "SettingsResourceScope"]})~"},
	{LA_SET_NAME_PLT, R"~({
		"title": "Name imported functions", "type": "boolean", "default": true,
		"description": "Name the PLT stubs of dynamically linked files, for example strlen instead of sub_120000830."})~"},
	{LA_SET_LIBC_TYPES, R"~({
		"title": "Add libc types", "type": "boolean", "default": true,
		"description": "Set the types of main and common libc functions, so that pointers like char* show up in the decompiled code."})~"},
	{LA_SET_MERGE_SPLIT, R"~({
		"title": "Merge split functions", "type": "boolean", "default": true,
		"description": "Merge functions that were wrongly split behind a conditional branch after the first analysis."})~"},
};

static BNSettings *settings()
{
	static BNSettings *handle = BNCreateSettings("default");
	return handle;
}

void la_register_settings()
{
	BNSettingsRegisterGroup(settings(), "loongarch64", "LoongArch64");
	for (const auto &s : SETTINGS)
		if (!BNSettingsRegisterSetting(settings(), s.key, s.properties))
			BNLogWarn("LoongArch64: could not register setting %s", s.key);
}

bool la_setting(const char *key, BNBinaryView *view)
{
	return BNSettingsGetBool(settings(), key, view, nullptr, nullptr);
}

static la_number_format number_format()
{
	char *value = BNSettingsGetString(settings(), LA_SET_IMMEDIATES, nullptr, nullptr, nullptr);
	const std::string_view v = value ? value : "";
	const auto format = v == "hex" ? la_number_format::hex : v == "decimal" ? la_number_format::decimal : la_number_format::automatic;
	BNFreeString(value);
	return format;
}

la_display la_read_display_settings()
{
	return {la_setting(LA_SET_ALIASES), la_setting(LA_SET_PCREL), la_setting(LA_SET_HIDE_BARRIERS), number_format()};
}

// The disassembler asks once per instruction, from many threads. Asking the core
// every time would be slow, so the values are read again at most twice a second.
la_display la_display_settings()
{
	static std::atomic<la_display> cached{la_read_display_settings()};
	static std::atomic<int64_t> next_read{0};

	const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
	    std::chrono::steady_clock::now().time_since_epoch()).count();
	int64_t due = next_read.load();
	if (now >= due && next_read.compare_exchange_strong(due, now + 500))
		cached = la_read_display_settings();
	return cached;
}

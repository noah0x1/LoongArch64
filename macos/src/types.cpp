#include <unordered_map>

#include "la64_bn.hpp"

// Binary Ninja ships no type libraries for LoongArch, so imports have no
// prototype and every char* or void* that goes through them ends up as int64_t.
// These are the glibc functions that show up most (LP64: size_t is uint64_t).
// FILE* is void* here to avoid defining a FILE struct in every database.
static const std::unordered_map<std::string_view, const char *> PROTOTYPES = {
	{"__libc_start_main", "int32_t __libc_start_main(int32_t (*main)(int32_t argc, char** argv, char** envp), int32_t argc, char** argv, void (*init)(), void (*fini)(), void (*rtld_fini)(), void* stack_end) __noreturn"},
	{"main", "int32_t main(int32_t argc, char** argv, char** envp)"},

	{"__stack_chk_fail", "void __stack_chk_fail() __noreturn"},
	{"abort", "void abort() __noreturn"},
	{"exit", "void exit(int32_t status) __noreturn"},
	{"_exit", "void _exit(int32_t status) __noreturn"},
	{"__assert_fail", "void __assert_fail(char const* assertion, char const* file, uint32_t line, char const* function) __noreturn"},

	{"strlen", "uint64_t strlen(char const* s)"},
	{"strnlen", "uint64_t strnlen(char const* s, uint64_t maxlen)"},
	{"strcmp", "int32_t strcmp(char const* s1, char const* s2)"},
	{"strncmp", "int32_t strncmp(char const* s1, char const* s2, uint64_t n)"},
	{"strcasecmp", "int32_t strcasecmp(char const* s1, char const* s2)"},
	{"strncasecmp", "int32_t strncasecmp(char const* s1, char const* s2, uint64_t n)"},
	{"strcpy", "char* strcpy(char* dest, char const* src)"},
	{"strncpy", "char* strncpy(char* dest, char const* src, uint64_t n)"},
	{"strcat", "char* strcat(char* dest, char const* src)"},
	{"strncat", "char* strncat(char* dest, char const* src, uint64_t n)"},
	{"strchr", "char* strchr(char const* s, int32_t c)"},
	{"strrchr", "char* strrchr(char const* s, int32_t c)"},
	{"strstr", "char* strstr(char const* haystack, char const* needle)"},
	{"strspn", "uint64_t strspn(char const* s, char const* accept)"},
	{"strcspn", "uint64_t strcspn(char const* s, char const* reject)"},
	{"strpbrk", "char* strpbrk(char const* s, char const* accept)"},
	{"strtok", "char* strtok(char* s, char const* delim)"},
	{"strdup", "char* strdup(char const* s)"},
	{"strndup", "char* strndup(char const* s, uint64_t n)"},
	{"strerror", "char* strerror(int32_t errnum)"},

	{"memcpy", "void* memcpy(void* dest, void const* src, uint64_t n)"},
	{"memmove", "void* memmove(void* dest, void const* src, uint64_t n)"},
	{"memset", "void* memset(void* s, int32_t c, uint64_t n)"},
	{"memcmp", "int32_t memcmp(void const* s1, void const* s2, uint64_t n)"},
	{"memchr", "void* memchr(void const* s, int32_t c, uint64_t n)"},
	{"malloc", "void* malloc(uint64_t size)"},
	{"calloc", "void* calloc(uint64_t nmemb, uint64_t size)"},
	{"realloc", "void* realloc(void* ptr, uint64_t size)"},
	{"free", "void free(void* ptr)"},

	{"puts", "int32_t puts(char const* s)"},
	{"putchar", "int32_t putchar(int32_t c)"},
	{"getchar", "int32_t getchar()"},
	{"printf", "int32_t printf(char const* format, ...)"},
	{"fprintf", "int32_t fprintf(void* stream, char const* format, ...)"},
	{"sprintf", "int32_t sprintf(char* str, char const* format, ...)"},
	{"snprintf", "int32_t snprintf(char* str, uint64_t size, char const* format, ...)"},
	{"__printf_chk", "int32_t __printf_chk(int32_t flag, char const* format, ...)"},
	{"__fprintf_chk", "int32_t __fprintf_chk(void* stream, int32_t flag, char const* format, ...)"},
	{"__sprintf_chk", "int32_t __sprintf_chk(char* str, int32_t flag, uint64_t strlen, char const* format, ...)"},
	{"__snprintf_chk", "int32_t __snprintf_chk(char* str, uint64_t maxlen, int32_t flag, uint64_t strlen, char const* format, ...)"},
	{"scanf", "int32_t scanf(char const* format, ...)"},
	{"sscanf", "int32_t sscanf(char const* str, char const* format, ...)"},
	{"__isoc99_scanf", "int32_t __isoc99_scanf(char const* format, ...)"},
	{"__isoc99_sscanf", "int32_t __isoc99_sscanf(char const* str, char const* format, ...)"},
	{"__isoc23_scanf", "int32_t __isoc23_scanf(char const* format, ...)"},
	{"__isoc23_sscanf", "int32_t __isoc23_sscanf(char const* str, char const* format, ...)"},
	{"perror", "void perror(char const* s)"},

	{"fopen", "void* fopen(char const* pathname, char const* mode)"},
	{"fclose", "int32_t fclose(void* stream)"},
	{"fread", "uint64_t fread(void* ptr, uint64_t size, uint64_t nmemb, void* stream)"},
	{"fwrite", "uint64_t fwrite(void const* ptr, uint64_t size, uint64_t nmemb, void* stream)"},
	{"fgets", "char* fgets(char* s, int32_t size, void* stream)"},
	{"fputs", "int32_t fputs(char const* s, void* stream)"},
	{"fgetc", "int32_t fgetc(void* stream)"},
	{"fputc", "int32_t fputc(int32_t c, void* stream)"},
	{"putc", "int32_t putc(int32_t c, void* stream)"},
	{"fflush", "int32_t fflush(void* stream)"},
	{"fseek", "int32_t fseek(void* stream, int64_t offset, int32_t whence)"},
	{"ftell", "int64_t ftell(void* stream)"},
	{"setvbuf", "int32_t setvbuf(void* stream, char* buf, int32_t mode, uint64_t size)"},
	{"getline", "int64_t getline(char** lineptr, uint64_t* n, void* stream)"},

	{"open", "int32_t open(char const* pathname, int32_t flags, ...)"},
	{"close", "int32_t close(int32_t fd)"},
	{"read", "int64_t read(int32_t fd, void* buf, uint64_t count)"},
	{"write", "int64_t write(int32_t fd, void const* buf, uint64_t count)"},
	{"mmap", "void* mmap(void* addr, uint64_t length, int32_t prot, int32_t flags, int32_t fd, int64_t offset)"},
	{"munmap", "int32_t munmap(void* addr, uint64_t length)"},
	{"mprotect", "int32_t mprotect(void* addr, uint64_t len, int32_t prot)"},
	{"getenv", "char* getenv(char const* name)"},
	{"system", "int32_t system(char const* command)"},

	{"atoi", "int32_t atoi(char const* nptr)"},
	{"atol", "int64_t atol(char const* nptr)"},
	{"strtol", "int64_t strtol(char const* nptr, char** endptr, int32_t base)"},
	{"strtoul", "uint64_t strtoul(char const* nptr, char** endptr, int32_t base)"},
	{"__isoc23_strtol", "int64_t __isoc23_strtol(char const* nptr, char** endptr, int32_t base)"},
	{"__isoc23_strtoul", "uint64_t __isoc23_strtoul(char const* nptr, char** endptr, int32_t base)"},
};

// A prototype from the user's own platform types (types/platform/linux-loongarch64.c)
static BNType *platform_type(BNPlatform *platform, const char *name)
{
	char *part = BNAllocString(name), *join = BNAllocString("::");
	BNQualifiedName qualified{};
	qualified.name = &part;
	qualified.join = join;
	qualified.nameCount = 1;
	BNType *type = BNGetPlatformFunctionByName(platform, &qualified, false);
	BNFreeString(part);
	BNFreeString(join);
	return type;
}

BNType *la_libc_type(BNBinaryView *view, BNPlatform *platform, const char *name)
{
	if (BNType *type = platform_type(platform, name))
		return type;
	const auto it = PROTOTYPES.find(name);
	if (it == PROTOTYPES.end())
		return nullptr;

	BNQualifiedNameAndType parsed{};
	char *errors = nullptr;
	if (!BNParseTypeString(view, it->second, &parsed, &errors, nullptr, true)) {
		BNLogWarn("LoongArch64: could not parse prototype of %s: %s", name, errors ? errors : "unknown error");
		BNFreeString(errors);
		return nullptr;
	}
	BNType *type = BNNewTypeReference(parsed.type);
	BNFreeQualifiedNameAndType(&parsed);
	return type;
}

// Only for binaries with symbols. In stripped ones the type of
// __libc_start_main's first parameter is all there is to go on.
void la_type_main(BNBinaryView *view, BNPlatform *platform)
{
	size_t count = 0;
	BNSymbol **symbols = BNGetSymbolsByRawName(view, "main", &count, nullptr);
	for (size_t i = 0; i < count; i++) {
		if (BNGetSymbolType(symbols[i]) != FunctionSymbol)
			continue;
		BNFunction *func = BNGetAnalysisFunction(view, platform, BNGetSymbolAddress(symbols[i]));
		if (!func)
			continue;
		if (BNType *type = la_libc_type(view, platform, "main")) {
			BNSetFunctionAutoType(func, type);
			BNFreeType(type);
		}
		BNFreeFunction(func);
	}
	BNFreeSymbolList(symbols, count);
}

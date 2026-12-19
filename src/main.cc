// wowcc multicall driver.

#include <fast_io.h>
#include <fast_io_dsal/array.h>
#include "wowcc/wasm2lua/tool.h"

namespace
{

bool str_eq(char const *a, char const *b) noexcept
{
	if (a == nullptr || b == nullptr)
	{
		return false;
	}
	while (*a != 0 && *b != 0)
	{
		if (*a != *b)
		{
			return false;
		}
		++a;
		++b;
	}
	return *a == 0 && *b == 0;
}

::std::size_t cstr_len(char const *s) noexcept
{
	::std::size_t n{};
	if (s == nullptr)
	{
		return 0;
	}
	while (s[n] != 0)
	{
		++n;
	}
	return n;
}

char const *base_name(char const *path) noexcept
{
	if (path == nullptr)
	{
		return "";
	}
	char const *last{path};
	for (char const *p{path}; *p != 0; ++p)
	{
		if (*p == '/' || *p == '\\')
		{
			last = p + 1;
		}
	}
	return last;
}

bool is_tool_name(char const *name) noexcept
{
	static constexpr ::fast_io::array<char const *, 20> tools{
		"cc",
		"c++",
		"wasm2lua",
		"objdump",
		"readobj",
		"readelf",
		"c++filt",
		"nm",
		"ar",
		"ranlib",
		"strip",
		"size",
		"strings",
		"addr2line",
		"symbolizer",
		"dwarfdump",
		"objcopy",
		"as",
		"ld",
		"stubify",
	};
	for (char const *t : tools)
	{
		if (str_eq(t, name))
		{
			return true;
		}
	}
	return false;
}

int run_tool(char const *tool, int argc, char **argv) throws
{
	if (tool == nullptr)
	{
		return 1;
	}
	if (str_eq(tool, "wasm2lua"))
	{
		return ::wowcc::wasm2lua::tool_main(argc, argv);
	}
	if (str_eq(tool, "help"))
	{
		::fast_io::io::println(::fast_io::out(),
							   "wowcc multicall compiler driver\n"
							   "Usage: wowcc --<tool> [args...]\n"
							   "       wowcc-<tool> [args...]\n"
							   "Tools: cc c++ wasm2lua objdump readobj readelf c++filt nm ar ranlib strip "
							   "size strings addr2line symbolizer dwarfdump objcopy as ld stubify");
		return 0;
	}
	::fast_io::io::perrln("wowcc: error: tool '",
						  ::fast_io::mnp::os_c_str(tool), "' is not implemented yet");
	return 1;
}

} // namespace

int main(int argc, char **argv)
try
{
	if (argc == 0 || argv == nullptr || argv[0] == nullptr)
	{
		return 1;
	}
	char const *base{base_name(argv[0])};
	::std::size_t blen{cstr_len(base)};
	if (blen > 4)
	{
		char const *ext{base + blen - 4};
		if (str_eq(ext, ".exe") || str_eq(ext, ".EXE"))
		{
			blen -= 4;
		}
	}
	if (blen > 6 && base[0] == 'w' && base[1] == 'o' && base[2] == 'w' && base[3] == 'c' &&
		base[4] == 'c' && base[5] == '-')
	{
		// Copy the tool name out of argv[0] so the .exe-stripped length is
		// respected.
		::fast_io::array<char, 64> tool_buf{};
		::std::size_t const tlen{blen - 6};
		if (tlen >= tool_buf.size())
		{
			return 2;
		}
		for (::std::size_t i{}; i < tlen; ++i)
		{
			tool_buf[i] = base[6 + i];
		}
		char const *tool{tool_buf.data()};
		if (str_eq(tool, "wasm2lua"))
		{
			return ::wowcc::wasm2lua::tool_main(argc, argv);
		}
		if (is_tool_name(tool))
		{
			return run_tool(tool, argc, argv);
		}
		::fast_io::io::perrln("wowcc: error: unknown tool '",
							  ::fast_io::mnp::os_c_str(tool), "'");
		return 2;
	}
	if (argc < 2 || argv[1] == nullptr)
	{
		return run_tool("help", argc, argv);
	}
	if (str_eq(argv[1], "--help") || str_eq(argv[1], "-h"))
	{
		if (argc >= 3 && argv[2] != nullptr && is_tool_name(argv[2]))
		{
			return run_tool(argv[2], argc - 2, argv + 2);
		}
		return run_tool("help", argc, argv);
	}
	if (str_eq(argv[1], "--version"))
	{
		::fast_io::io::println(::fast_io::out(), "wowcc 0.1.0");
		return 0;
	}
	if (argv[1][0] == '-' && argv[1][1] == '-')
	{
		char const *tool{argv[1] + 2};
		if (is_tool_name(tool))
		{
			return run_tool(tool, argc - 1, argv + 1);
		}
		::fast_io::io::perrln("wowcc: error: unknown option '",
							  ::fast_io::mnp::os_c_str(argv[1]), "'");
		return 2;
	}
	::fast_io::io::perrln("wowcc: error: expected --<tool> or a wowcc-<tool> symlink");
	return 2;
}
catch throws(::std::error e)
{
	::fast_io::io::perrln(e);
	return 1;
}

// wowcc multicall driver.

#include <fast_io.h>
#include <fast_io_dsal/array.h>
#include <fast_io_dsal/string_view.h>
#include "wowcc/wasm2lua/tool.h"

namespace
{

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
	::fast_io::cstring_view const view{::fast_io::mnp::os_c_str(name)};
	static constexpr ::fast_io::array<::fast_io::cstring_view, 20> tools{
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
	for (::fast_io::cstring_view const &t : tools)
	{
		if (view == t)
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
	::fast_io::cstring_view const view{::fast_io::mnp::os_c_str(tool)};
	if (view == "wasm2lua")
	{
		return ::wowcc::wasm2lua::tool_main(argc, argv);
	}
	if (view == "help")
	{
		::fast_io::io::print(::fast_io::out(),
							 "wowcc multicall compiler driver\n"
							 "Usage: wowcc --<tool> [args...]\n"
							 "       wowcc-<tool> [args...]\n"
							 "Tools: cc c++ wasm2lua objdump readobj readelf c++filt nm ar ranlib strip "
							 "size strings addr2line symbolizer dwarfdump objcopy as ld stubify\n");
		return 0;
	}
	::fast_io::io::perr("wowcc: error: tool '",
						::fast_io::mnp::os_c_str(tool), "' is not implemented yet\n");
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
	::std::size_t blen{::fast_io::cstr_len(base)};
	if (blen > 4)
	{
		char const *ext{base + blen - 4};
		::fast_io::cstring_view const ext_view{::fast_io::mnp::os_c_str(ext)};
		if (ext_view == ".exe" || ext_view == ".EXE")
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
		::fast_io::cstring_view const tool_view{::fast_io::mnp::os_c_str(tool)};
		if (tool_view == "wasm2lua")
		{
			return ::wowcc::wasm2lua::tool_main(argc, argv);
		}
		if (is_tool_name(tool))
		{
			return run_tool(tool, argc, argv);
		}
		::fast_io::io::perr("wowcc: error: unknown tool '",
							::fast_io::mnp::os_c_str(tool), "'\n");
		return 2;
	}
	if (argc < 2 || argv[1] == nullptr)
	{
		return run_tool("help", argc, argv);
	}
	::fast_io::cstring_view const arg1{::fast_io::mnp::os_c_str(argv[1])};
	if (arg1 == "--help" || arg1 == "-h")
	{
		if (argc >= 3 && argv[2] != nullptr && is_tool_name(argv[2]))
		{
			return run_tool(argv[2], argc - 2, argv + 2);
		}
		return run_tool("help", argc, argv);
	}
	if (arg1 == "--version")
	{
		::fast_io::io::print(::fast_io::out(), "wowcc 0.1.0\n");
		return 0;
	}
	if (argv[1][0] == '-' && argv[1][1] == '-')
	{
		char const *tool{argv[1] + 2};
		if (is_tool_name(tool))
		{
			return run_tool(tool, argc - 1, argv + 1);
		}
		::fast_io::io::perr("wowcc: error: unknown option '",
							::fast_io::mnp::os_c_str(argv[1]), "'\n");
		return 2;
	}
	::fast_io::io::perr("wowcc: error: expected --<tool> or a wowcc-<tool> symlink\n");
	return 2;
}
catch throws(::std::error e)
{
	::fast_io::io::perrln(e);
	return 1;
}

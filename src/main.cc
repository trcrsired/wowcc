// wowcc multicall driver.

#include <fast_io.h>
#include <fast_io_dsal/array.h>
#include <fast_io_dsal/string_view.h>
#include <fast_io_dsal/vector.h>
#include "wowcc/wasm2lua/tool.h"

namespace
{

using arg_list = ::fast_io::vector<::fast_io::cstring_view>;

::fast_io::string_view base_name(::fast_io::cstring_view path) noexcept
{
	::std::size_t start{};
	for (::std::size_t i{}, n{path.size()}; i != n; ++i)
	{
		if (path[i] == '/' || path[i] == '\\')
		{
			start = i + 1;
		}
	}
	return path.subview(start);
}

bool is_tool_name(::fast_io::string_view name) noexcept
{
	static constexpr ::fast_io::array<::fast_io::string_view, 20> tools{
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
	for (::fast_io::string_view const &t : tools)
	{
		if (name == t)
		{
			return true;
		}
	}
	return false;
}

arg_list args_from(arg_list const &args, ::std::size_t start)
{
	arg_list out;
	out.reserve(args.size() - start);
	for (::std::size_t i{start}, n{args.size()}; i != n; ++i)
	{
		out.push_back(args[i]);
	}
	return out;
}

int run_tool(::fast_io::string_view tool, ::fast_io::cstring_view program, arg_list const &args,
			 ::std::size_t start) throws
{
	if (tool == "wasm2lua")
	{
		arg_list const tool_args{args_from(args, start)};
		return ::wowcc::wasm2lua::tool_main(program, tool_args);
	}
	if (tool == "help")
	{
		::fast_io::io::print(::fast_io::out(),
							 "wowcc multicall compiler driver\n"
							 "Usage: wowcc --<tool> [args...]\n"
							 "       wowcc-<tool> [args...]\n"
							 "Tools: cc c++ wasm2lua objdump readobj readelf c++filt nm ar ranlib strip "
							 "size strings addr2line symbolizer dwarfdump objcopy as ld stubify\n");
		return 0;
	}
	::fast_io::io::perr("wowcc: error: tool '", tool, "' is not implemented yet\n");
	return 1;
}

} // namespace

int main(int argc, char **argv)
try
{
	if (argc <= 0 || argv == nullptr)
	{
		return 1;
	}
	arg_list args;
	args.reserve(static_cast<::std::size_t>(argc));
	for (::std::int_least32_t i{}, n{static_cast<::std::int_least32_t>(argc)}; i != n; ++i)
	{
		if (argv[i] == nullptr)
		{
			continue;
		}
		args.push_back(::fast_io::cstring_view{::fast_io::mnp::os_c_str(argv[i])});
	}
	if (args.is_empty())
	{
		return 1;
	}
	::fast_io::string_view const base{base_name(args[0])};
	::fast_io::string_view const stem{base.ends_with(".exe") || base.ends_with(".EXE")
										  ? base.subview(0, base.size() - 4)
										  : base};
	if (stem.size() > 6 && stem.starts_with("wowcc-"))
	{
		::fast_io::string_view const tool{stem.subview(6)};
		if (is_tool_name(tool))
		{
			return run_tool(tool, args[0], args, 1);
		}
		::fast_io::io::perr("wowcc: error: unknown tool '", tool, "'\n");
		return 2;
	}
	if (args.size() < 2)
	{
		return run_tool("help", args[0], args, 1);
	}
	::fast_io::cstring_view const &arg1{args[1]};
	if (arg1 == "--help" || arg1 == "-h")
	{
		if (args.size() >= 3)
		{
			::fast_io::string_view const tool{args[2]};
			if (is_tool_name(tool))
			{
				return run_tool(tool, ::fast_io::cstring_view{"wowcc-wasm2lua"}, args, 3);
			}
		}
		return run_tool("help", args[0], args, 1);
	}
	if (arg1 == "--version")
	{
		::fast_io::io::print(::fast_io::out(), "wowcc 0.1.0\n");
		return 0;
	}
	if (arg1.starts_with("--"))
	{
		::fast_io::string_view const option{arg1};
		::fast_io::string_view const tool{option.subview(2)};
		if (is_tool_name(tool))
		{
			return run_tool(tool, ::fast_io::cstring_view{"wowcc-wasm2lua"}, args, 2);
		}
		::fast_io::io::perr("wowcc: error: unknown option '", arg1, "'\n");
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

#include "internal.h"
#include "wowcc/wasm2lua/tool.h"

#if !defined(WOWCC_VERSION)
#define WOWCC_VERSION "0.1.0"
#endif

namespace wowcc::wasm2lua
{

namespace
{

void print_usage(::fast_io::cstring_view program) throws
{
	::fast_io::io::print("Usage: ", program,
						 " [options] <input.wasm>\n"
						 "Options:\n"
						 "  --target=vanillalua-wow   select the Lua 5.1/WoW target (default)\n"
						 "  --wow-namespace=<path>    emit a WoW AddOn module that exports via ns.<path>\n"
						 "  -o <file>                 write generated Lua to <file> (default: stdout)\n"
						 "  -O...                     accepted and ignored for now\n"
						 "  --check                   parse and validate only\n"
						 "  --help, --version\n");
}

void write_all_text(str const &path, str const &content) throws
{
	auto cv = ::fast_io::mnp::code_cvt<::fast_io::encoding_scheme::execution_charset,
									   ::fast_io::encoding_scheme::utf>(content);
	if (path.size() == 1 && path.front() == '-')
	{
		::fast_io::io::print(cv);
		return;
	}
	::fast_io::obuf_file obf(path);
	::fast_io::io::print(obf, cv);
}

void print_diag(::fast_io::cstring_view program) throws
{
	::fast_io::io::perrln(program, ": error: ", g_diag.file, ":", g_diag.offset, ": ", g_diag.message);
}

} // namespace

int tool_main(::fast_io::cstring_view program,
			  ::fast_io::vector<::fast_io::cstring_view> const &args) throws
{
	if (args.is_empty())
	{
		print_usage(program);
		return 2;
	}

	str input_path;
	str output_path;
	bool have_input{};
	bool have_output{};
	bool check_only{};
	bool strip{};
	bool memtag{};
	bool no_bounds_check{};
	bool end_options{};
	str target;
	target.assign("vanillalua-wow");
	str wow_namespace;

	for (sz i{}, n{args.size()}; i != n; ++i)
	{
		::fast_io::cstring_view const &arg{args[i]};
		if (!end_options && arg == "--")
		{
			end_options = true;
			continue;
		}
		if (!end_options && (arg == "--help" || arg == "-h"))
		{
			print_usage(program);
			return 0;
		}
		if (!end_options && arg == "--version")
		{
			::fast_io::io::print("wowcc-wasm2lua " WOWCC_VERSION "\n");
			return 0;
		}
		if (!end_options && arg == "--check")
		{
			check_only = true;
			continue;
		}
		if (!end_options && arg.starts_with("--target="))
		{
			target.assign(arg.subview(9));
			continue;
		}
		if (!end_options && arg == "--target")
		{
			if (i + 1 >= args.size())
			{
				::fast_io::io::perr(program, ": error: --target requires an argument\n");
				return 2;
			}
			++i;
			target.assign(::fast_io::string_view{args[i]});
			continue;
		}
		if (!end_options && arg.starts_with("--wow-namespace="))
		{
			wow_namespace.assign(arg.subview(16));
			continue;
		}
		if (!end_options && arg == "--wow-namespace")
		{
			if (i + 1 >= args.size())
			{
				::fast_io::io::perr(program, ": error: --wow-namespace requires an argument\n");
				return 2;
			}
			++i;
			wow_namespace.assign(::fast_io::string_view{args[i]});
			continue;
		}
		if (!end_options && (arg == "-o" || arg == "--output"))
		{
			if (i + 1 >= args.size())
			{
				::fast_io::io::perr(program, ": error: -o requires a file path\n");
				return 2;
			}
			++i;
			output_path.assign(::fast_io::string_view{args[i]});
			have_output = true;
			continue;
		}
		if (!end_options && arg.starts_with("--output="))
		{
			output_path.assign(arg.subview(9));
			have_output = true;
			continue;
		}
		if (!end_options && arg.starts_with("-o") && arg.size() > 2)
		{
			output_path.assign(arg.subview(2));
			have_output = true;
			continue;
		}
		if (!end_options && (arg == "-s" || arg == "--strip"))
		{
			strip = true;
			continue;
		}
		if (!end_options && arg == "-fsanitize=memtag")
		{
			memtag = true;
			continue;
		}
		if (!end_options && arg == "-fno-sanitize=memtag")
		{
			memtag = false;
			continue;
		}
		if (!end_options && (arg == "-fno-bounds-check" || arg == "--no-bounds-check"))
		{
			no_bounds_check = true;
			continue;
		}
		if (!end_options && arg.starts_with("-O"))
		{
			// Optimization levels are accepted but currently ignored.
			continue;
		}
		if (!end_options && arg.starts_with("-"))
		{
			::fast_io::io::perrln(program, ": error: unknown option ", arg);
			return 2;
		}
		if (have_input)
		{
			::fast_io::io::perr(program, ": error: more than one input file\n");
			return 2;
		}
		input_path.assign(::fast_io::string_view{arg});
		have_input = true;
	}
	if (target != "vanillalua-wow")
	{
		::fast_io::io::perr(program, ": error: unsupported target '", target,
							"' (expected vanillalua-wow)\n");
		return 2;
	}
	if (!wow_namespace.is_empty())
	{
		bool valid{true};
		bool at_start{true};
		for (sz i{}, n{wow_namespace.size()}; i != n; ++i)
		{
			unsigned char const c{static_cast<unsigned char>(wow_namespace[i])};
			bool const alpha{(c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'};
			bool const digit{c >= '0' && c <= '9'};
			if (c == '.')
			{
				if (at_start)
				{
					valid = false;
					break;
				}
				at_start = true;
			}
			else if (at_start)
			{
				if (!alpha)
				{
					valid = false;
					break;
				}
				at_start = false;
			}
			else if (!(alpha || digit))
			{
				valid = false;
				break;
			}
		}
		if (at_start)
		{
			valid = false;
		}
		if (!valid)
		{
			::fast_io::io::perrln(program, ": error: --wow-namespace must be a dot-separated Lua identifier path");
			return 2;
		}
		if (!::fast_io::string_view{wow_namespace.c_str(), wow_namespace.size()}.starts_with("wasm2lua."))
		{
			::fast_io::io::perrln(program, ": error: --wow-namespace must start with 'wasm2lua.' (for example wasm2lua.HelloCpp)");
			return 2;
		}
	}
	if (!have_input)
	{
		::fast_io::io::perr(program, ": error: missing input file\n");
		print_usage(program);
		return 2;
	}
	if (!have_output && !check_only)
	{
		output_path.assign("-");
		have_output = true;
	}

	try
	{
		g_diag.file = input_path;
		g_diag.active = false;
		::fast_io::native_file_loader bytes{input_path};
		wasm_module mod{parse_wasm(::fast_io::span<char const>{::fast_io::freestanding::from_range, bytes},
								   input_path)};
		if (check_only)
		{
			return 0;
		}
		emit_options opts{};
		opts.target = target;
		opts.strip = strip;
		opts.memtag = memtag;
		opts.no_bounds_check = no_bounds_check;
		opts.wow_namespace = wow_namespace;
		str lua{emit_lua(mod, input_path, opts)};
		write_all_text(output_path, lua);
		return 0;
	}
	catch throws(::std::error e)
	{
		if (g_diag.active)
		{
			print_diag(program);
		}
		else
		{
			::fast_io::io::perrln(program, ": error: ", e);
		}
		return 1;
	}
}

} // namespace wowcc::wasm2lua

#include "internal.h"
#include <fast_io_device.h>
#include <fast_io_dsal/algorithms/copy.h>
#include "wowcc/wasm2lua/tool.h"

#if !defined(WOWCC_VERSION)
#define WOWCC_VERSION "0.1.0"
#endif

namespace wowcc::wasm2lua
{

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

bool starts_with(char const *s, char const *prefix) noexcept
{
	if (s == nullptr || prefix == nullptr)
	{
		return false;
	}
	while (*prefix != 0)
	{
		if (*s != *prefix)
		{
			return false;
		}
		++s;
		++prefix;
	}
	return true;
}

void print_usage(char const *program) throws
{
	::fast_io::io::println(::fast_io::out(), "Usage: ", ::fast_io::mnp::os_c_str(program),
						   " [options] <input.wasm>");
	::fast_io::io::println(::fast_io::out(), "Options:");
	::fast_io::io::println(::fast_io::out(), "  --target=vanillalua-wow   select the Lua 5.1/WoW target (default)");
	::fast_io::io::println(::fast_io::out(), "  -o <file>                 write generated Lua to <file> (default: stdout)");
	::fast_io::io::println(::fast_io::out(), "  -O...                     accepted and ignored for now");
	::fast_io::io::println(::fast_io::out(), "  --check                   parse and validate only");
	::fast_io::io::println(::fast_io::out(), "  --help, --version");
}

vec<u8> read_all_file(str const &path) throws
{
	::fast_io::native_file_loader loader(::fast_io::mnp::os_c_str(path.data()));
	sz const n{loader.size()};
	vec<u8> out;
	out.resize(n);
	if (n != 0)
	{
		::fast_io::algorithms::copy_n_iters(loader.data(), n, out.data());
	}
	return out;
}

void write_all_text(str const &path, str const &content) throws
{
	auto cv = ::fast_io::mnp::code_cvt<::fast_io::encoding_scheme::execution_charset,
									   ::fast_io::encoding_scheme::utf>(
		::fast_io::basic_io_scatter_t<char>{content.data(), content.size()});
	if (path.size() == 1 && path[0] == '-')
	{
		::fast_io::io::print(::fast_io::out(), cv);
		return;
	}
	::fast_io::obuf_file obf(::fast_io::mnp::os_c_str(path.data()));
	::fast_io::io::print(obf, cv);
}

void print_diag(char const *program) throws
{
	::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: ",
						::fast_io::mnp::os_c_str(g_diag.file.data()), ":", g_diag.offset, ": ",
						::fast_io::mnp::os_c_str(g_diag.message.data()), "\n");
}

} // namespace

int tool_main(int argc, char **argv) throws
{
	if (argc == 0)
	{
		return 1;
	}
	char const *program{"wowcc-wasm2lua"};
	if (argc > 0 && argv != nullptr && argv[0] != nullptr && argv[0][0] != '-')
	{
		program = argv[0];
	}
	if (argc == 1)
	{
		print_usage(program);
		return 2;
	}

	str input_path;
	str output_path;
	bool have_input{};
	bool have_output{};
	bool check_only{};
	bool end_options{};
	str target;
	append_cstr(target, "vanillalua-wow");

	for (::std::int_least32_t i{1}; i < argc; ++i)
	{
		char const *arg{argv[i]};
		if (arg == nullptr)
		{
			continue;
		}
		if (!end_options && str_eq(arg, "--"))
		{
			end_options = true;
			continue;
		}
		if (!end_options && (str_eq(arg, "--help") || str_eq(arg, "-h")))
		{
			print_usage(program);
			return 0;
		}
		if (!end_options && str_eq(arg, "--version"))
		{
			::fast_io::io::println(::fast_io::out(), "wowcc-wasm2lua ", WOWCC_VERSION);
			return 0;
		}
		if (!end_options && str_eq(arg, "--check"))
		{
			check_only = true;
			continue;
		}
		if (!end_options && starts_with(arg, "--target="))
		{
			target.clear();
			append_cstr(target, arg + 9);
			continue;
		}
		if (!end_options && str_eq(arg, "--target"))
		{
			if (i + 1 >= argc)
			{
				::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: --target requires an argument\n");
				return 2;
			}
			++i;
			target.clear();
			append_cstr(target, argv[i]);
			continue;
		}
		if (!end_options && (str_eq(arg, "-o") || str_eq(arg, "--output")))
		{
			if (i + 1 >= argc)
			{
				::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: -o requires a file path\n");
				return 2;
			}
			++i;
			output_path.clear();
			append_cstr(output_path, argv[i]);
			have_output = true;
			continue;
		}
		if (!end_options && starts_with(arg, "--output="))
		{
			output_path.clear();
			append_cstr(output_path, arg + 9);
			have_output = true;
			continue;
		}
		if (!end_options && starts_with(arg, "-o") && arg[2] != 0)
		{
			output_path.clear();
			append_cstr(output_path, arg + 2);
			have_output = true;
			continue;
		}
		if (!end_options && arg[0] == '-' && arg[1] == 'O')
		{
			// Optimization levels are accepted but currently ignored.
			continue;
		}
		if (!end_options && arg[0] == '-')
		{
			::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: unknown option ",
								::fast_io::mnp::os_c_str(arg), "\n");
			return 2;
		}
		if (have_input)
		{
			::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: more than one input file\n");
			return 2;
		}
		input_path.clear();
		append_cstr(input_path, arg);
		have_input = true;
	}
	if (str_eq(target.data(), "vanillalua-wow") == false)
	{
		::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: unsupported target '",
							::fast_io::mnp::os_c_str(target.data()), "' (expected vanillalua-wow)\n");
		return 2;
	}
	if (!have_input)
	{
		::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: missing input file\n");
		print_usage(program);
		return 2;
	}
	if (!have_output && !check_only)
	{
		output_path.clear();
		append_cstr(output_path, "-");
		have_output = true;
	}

	try
	{
		g_diag.file = input_path;
		g_diag.active = false;
		vec<u8> bytes{read_all_file(input_path)};
		wasm_module mod{parse_wasm(bytes.data(), bytes.size(), input_path)};
		if (check_only)
		{
			return 0;
		}
		emit_options opts{};
		opts.target = target;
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
			::fast_io::io::perr(::fast_io::mnp::os_c_str(program), ": error: ");
			::fast_io::io::perrln(e);
		}
		return 1;
	}
}

} // namespace wowcc::wasm2lua

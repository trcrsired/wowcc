#pragma once

#include <fast_io.h>
#include <fast_io_dsal/string.h>
#include <fast_io_dsal/string_view.h>
#include <fast_io_dsal/vector.h>

namespace wowcc::wasm2lua
{

using u8 = ::std::uint_least8_t;
using i8 = ::std::int_least8_t;
using u16 = ::std::uint_least16_t;
using i16 = ::std::int_least16_t;
using u32 = ::std::uint_least32_t;
using i32 = ::std::int_least32_t;
using u64 = ::std::uint_least64_t;
using i64 = ::std::int_least64_t;
using sz = ::std::size_t;

using str = ::fast_io::basic_string<char>;
template <typename T>
using vec = ::fast_io::vector<T>;

inline void append_bytes(str &out, char const *p, sz n)
{
	out.append(::fast_io::containers::basic_string_view<char>{p, n});
}

inline void append_cstr(str &out, char const *p)
{
	sz n{};
	while (p[n] != 0)
	{
		++n;
	}
	append_bytes(out, p, n);
}

inline void append_str(str &out, str const &s)
{
	out.append(s);
}

template <typename T>
inline void append_num(str &out, T value)
{
	out.append(::fast_io::concat_fast_io(value));
}

struct diagnostic_state
{
	str file;
	str message;
	sz offset{};
	bool active{};
};

inline diagnostic_state g_diag;

[[noreturn]] inline void fail(str const &message, sz offset) throws
{
	g_diag.active = true;
	g_diag.offset = offset;
	g_diag.message = message;
	throw throws::std::errc::invalid_argument;
}

[[noreturn]] inline void fail_cstr(char const *message, sz offset) throws
{
	str m;
	append_cstr(m, message);
	fail(m, offset);
}

enum class valtype : u8
{
	i32 = 0x7F,
	i64 = 0x7E,
	f32 = 0x7D,
	f64 = 0x7C,
};

inline bool is_valtype_byte(u8 b) noexcept
{
	return b == 0x7F || b == 0x7E || b == 0x7D || b == 0x7C;
}

inline valtype valtype_from_byte(u8 b) throws
{
	switch (b)
	{
	case 0x7F:
		return valtype::i32;
	case 0x7E:
		return valtype::i64;
	case 0x7D:
		return valtype::f32;
	case 0x7C:
		return valtype::f64;
	default:
		fail_cstr("unsupported or invalid value type", 0);
	}
}

inline char const *valtype_name(valtype t) noexcept
{
	switch (t)
	{
	case valtype::i32:
		return "i32";
	case valtype::i64:
		return "i64";
	case valtype::f32:
		return "f32";
	case valtype::f64:
		return "f64";
	}
	return "?";
}

struct functype
{
	vec<valtype> params;
	vec<valtype> results;
};

struct limits
{
	u32 min{};
	u32 max{};
	bool has_max{};
};

enum class import_kind : u8
{
	func = 0,
	table = 1,
	memory = 2,
	global = 3,
};

enum class export_kind : u8
{
	func = 0,
	table = 1,
	memory = 2,
	global = 3,
};

struct import_entry
{
	vec<u8> module_name;
	vec<u8> field_name;
	import_kind kind{};
	u32 type_index{};
	valtype global_type{};
	bool global_mutable{};
	limits lim{};
};

struct table_desc
{
	limits lim{};
	bool imported{};
	u32 import_index{};
};

struct memory_desc
{
	limits lim{};
	bool imported{};
	u32 import_index{};
};

struct const_expr
{
	valtype type{};
	bool is_global_get{};
	u32 global_index{};
	u64 bits{};
};

struct global_desc
{
	valtype type{};
	bool mut{};
	bool imported{};
	u32 import_index{};
	const_expr init{};
};

struct export_entry
{
	vec<u8> name;
	export_kind kind{};
	u32 index{};
};

struct elem_segment
{
	u32 table_index{};
	const_expr offset{};
	vec<u32> func_indices;
};

struct data_segment
{
	u32 memory_index{};
	bool passive{};
	const_expr offset{};
	vec<u8> bytes;
};

struct instr
{
	u16 op{};
	i64 imm{};
	u32 a{};
	u32 b{};
	u64 offset{};
	vec<u32> labels;
	sz src_offset{};
};

struct local_decl
{
	u32 count{};
	valtype type{};
};

struct func_body
{
	vec<local_decl> locals;
	vec<instr> code;
	sz body_offset{};
};

struct wasm_module
{
	vec<functype> types;
	vec<import_entry> imports;
	vec<u32> func_type_indices;
	vec<table_desc> tables;
	vec<memory_desc> memories;
	vec<global_desc> globals;
	vec<export_entry> exports;
	vec<elem_segment> elems;
	vec<data_segment> data;
	vec<func_body> bodies;
	u32 imported_func_count{};
	u32 imported_table_count{};
	u32 imported_memory_count{};
	u32 imported_global_count{};
	bool has_start{};
	u32 start_index{};
	bool has_data_count{};
	u32 data_count{};
};

wasm_module parse_wasm(u8 const *data, sz size, str const &filename) throws;
void validate_module(wasm_module const &mod, str const &filename) throws;

struct emit_options
{
	str target;
	bool optimize_ignored{};
};

str emit_lua(wasm_module const &mod, str const &filename, emit_options const &opts) throws;

} // namespace wowcc::wasm2lua

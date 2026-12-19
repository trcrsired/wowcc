#include "internal.h"

namespace wowcc::wasm2lua
{

namespace
{

bool name_equal(vec<u8> const &a, vec<u8> const &b) noexcept
{
	if (a.size() != b.size())
	{
		return false;
	}
	for (sz i{}; i < a.size(); ++i)
	{
		if (a[i] != b[i])
		{
			return false;
		}
	}
	return true;
}

void check_limits(limits const &lim, u64 cap, sz offset) throws
{
	if (lim.has_max && lim.min > lim.max)
	{
		fail_cstr("limits minimum exceeds maximum", offset);
	}
	if (static_cast<u64>(lim.min) > cap)
	{
		fail_cstr("limits minimum exceeds target limit", offset);
	}
	if (lim.has_max && static_cast<u64>(lim.max) > cap)
	{
		fail_cstr("limits maximum exceeds target limit", offset);
	}
}

valtype const_expr_type(wasm_module const &mod, const_expr const &e, sz offset) throws
{
	if (e.is_global_get)
	{
		if (e.global_index >= mod.globals.size())
		{
			fail_cstr("global index out of range in constant expression", offset);
		}
		global_desc const &g{mod.globals[e.global_index]};
		if (!g.imported || g.mut)
		{
			fail_cstr("constant expression global.get must reference an imported immutable global", offset);
		}
		return g.type;
	}
	return e.type;
}

} // namespace

void validate_module(wasm_module const &mod, str const &filename) throws
{
	(void)filename;
	// Types are validated while parsing; check function type indices.
	for (sz i{}; i < mod.func_type_indices.size(); ++i)
	{
		if (mod.func_type_indices[i] >= mod.types.size())
		{
			fail_cstr("function type index out of range", 0);
		}
	}
	if (mod.tables.size() > 1)
	{
		fail_cstr("multiple tables are not supported", 0);
	}
	if (mod.memories.size() > 1)
	{
		fail_cstr("multiple memories are not supported", 0);
	}
	for (sz i{}; i < mod.tables.size(); ++i)
	{
		check_limits(mod.tables[i].lim, 4294967295ull, 0);
	}
	for (sz i{}; i < mod.memories.size(); ++i)
	{
		check_limits(mod.memories[i].lim, 65536ull, 0);
	}
	// Globals.
	for (sz i{}; i < mod.globals.size(); ++i)
	{
		global_desc const &g{mod.globals[i]};
		if (!g.imported)
		{
			valtype const t{const_expr_type(mod, g.init, 0)};
			if (t != g.type)
			{
				fail_cstr("global initializer type mismatch", 0);
			}
		}
	}
	// Exports.
	for (sz i{}; i < mod.exports.size(); ++i)
	{
		export_entry const &e{mod.exports[i]};
		for (sz j{}; j < i; ++j)
		{
			if (name_equal(e.name, mod.exports[j].name))
			{
				fail_cstr("duplicate export name", 0);
			}
		}
		switch (e.kind)
		{
		case export_kind::func:
			if (e.index >= mod.func_type_indices.size())
			{
				fail_cstr("exported function index out of range", 0);
			}
			break;
		case export_kind::table:
			if (e.index >= mod.tables.size())
			{
				fail_cstr("exported table index out of range", 0);
			}
			break;
		case export_kind::memory:
			if (e.index >= mod.memories.size())
			{
				fail_cstr("exported memory index out of range", 0);
			}
			break;
		case export_kind::global:
			if (e.index >= mod.globals.size())
			{
				fail_cstr("exported global index out of range", 0);
			}
			break;
		}
	}
	// Start function.
	if (mod.has_start)
	{
		if (mod.start_index >= mod.func_type_indices.size())
		{
			fail_cstr("start function index out of range", 0);
		}
		functype const &ft{mod.types[mod.func_type_indices[mod.start_index]]};
		if (ft.params.size() != 0 || ft.results.size() != 0)
		{
			fail_cstr("start function must have type [] -> []", 0);
		}
	}
	// Element segments.
	for (sz i{}; i < mod.elems.size(); ++i)
	{
		elem_segment const &seg{mod.elems[i]};
		if (seg.table_index >= mod.tables.size())
		{
			fail_cstr("element segment table index out of range", 0);
		}
		if (const_expr_type(mod, seg.offset, 0) != valtype::i32)
		{
			fail_cstr("element segment offset must be i32", 0);
		}
		for (sz j{}; j < seg.func_indices.size(); ++j)
		{
			if (seg.func_indices[j] >= mod.func_type_indices.size())
			{
				fail_cstr("element segment function index out of range", 0);
			}
		}
	}
	if (mod.has_data_count && mod.data_count != mod.data.size())
	{
		fail_cstr("data count section does not match data segment count", 0);
	}
	// Data segments.
	for (sz i{}; i < mod.data.size(); ++i)
	{
		data_segment const &seg{mod.data[i]};
		if (seg.passive)
		{
			continue;
		}
		if (seg.memory_index >= mod.memories.size())
		{
			fail_cstr("data segment memory index out of range", 0);
		}
		if (const_expr_type(mod, seg.offset, 0) != valtype::i32)
		{
			fail_cstr("data segment offset must be i32", 0);
		}
	}
}

} // namespace wowcc::wasm2lua

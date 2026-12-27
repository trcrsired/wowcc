#include "internal.h"

namespace wowcc::wasm2lua
{

namespace
{

class byte_reader
{
public:
	byte_reader(::fast_io::span<char const> data, sz base_offset) noexcept
		: data_(data), base_offset_(base_offset)
	{
	}

	sz pos() const noexcept
	{
		return pos_;
	}

	sz absolute() const noexcept
	{
		return base_offset_ + pos_;
	}

	sz remaining() const noexcept
	{
		return data_.size() - pos_;
	}

	[[noreturn]] void bad(::fast_io::string_view msg) const throws
	{
		fail_msg(msg, absolute());
	}

	u8 read_u8() throws
	{
		if (pos_ >= data_.size())
		{
			bad("unexpected end of input");
		}
		return static_cast<u8>(data_[pos_++]);
	}

	::fast_io::span<char const> read_bytes(sz n) throws
	{
		if (n > remaining())
		{
			bad("unexpected end of input");
		}
		auto p{data_.subspan_unchecked(pos_, n)};
		pos_ += n;
		return p;
	}

	void skip(sz n) throws
	{
		if (n > remaining())
		{
			bad("unexpected end of input");
		}
		pos_ += n;
	}

	u32 read_fixed_u32() throws
	{
		auto p{read_bytes(4)};
		return static_cast<u32>(static_cast<u8>(p.front())) | (static_cast<u32>(static_cast<u8>(p[1])) << 8) |
			   (static_cast<u32>(static_cast<u8>(p[2])) << 16) |
			   (static_cast<u32>(static_cast<u8>(p.back())) << 24);
	}

	u64 read_fixed_u64() throws
	{
		u64 lo{static_cast<u64>(read_fixed_u32())};
		u64 hi{static_cast<u64>(read_fixed_u32())};
		return lo | (hi << 32);
	}

	u64 read_uleb(u32 max_bits) throws
	{
		u64 result{};
		u32 shift{};
		u32 bytes{};
		u32 const max_bytes{(max_bits + 6u) / 7u};
		for (;;)
		{
			u8 const b{read_u8()};
			++bytes;
			if (bytes > max_bytes)
			{
				bad("unsigned LEB128 too long");
			}
			if (shift >= 64)
			{
				bad("unsigned LEB128 too long");
			}
			u64 low{static_cast<u64>(b & 0x7F)};
			if (shift + 7 > 64)
			{
				u32 const avail{64 - shift};
				if ((low >> avail) != 0)
				{
					bad("unsigned LEB128 overflow");
				}
				low &= ((static_cast<u64>(1) << avail) - 1);
			}
			result |= low << shift;
			if ((b & 0x80) == 0)
			{
				if (max_bits < 64 && (result >> max_bits) != 0)
				{
					bad("unsigned LEB128 overflow");
				}
				return result;
			}
			shift += 7;
		}
	}

	i64 read_sleb(u32 max_bits) throws
	{
		u64 result{};
		u32 shift{};
		u32 bytes{};
		u8 last{};
		u32 const max_bytes{(max_bits + 6u) / 7u};
		for (;;)
		{
			last = read_u8();
			++bytes;
			if (bytes > max_bytes)
			{
				bad("signed LEB128 too long");
			}
			if (shift < 64)
			{
				u64 low{static_cast<u64>(last & 0x7F)};
				if (shift + 7 > 64)
				{
					u32 const avail{64 - shift};
					u8 const sign_bit{static_cast<u8>((low >> (avail - 1)) & 1)};
					u8 const upper{static_cast<u8>(low >> avail)};
					u8 const expected{static_cast<u8>(sign_bit ? ((1u << (7 - avail)) - 1u) : 0u)};
					if (upper != expected)
					{
						bad("signed LEB128 overflow");
					}
					low &= ((static_cast<u64>(1) << avail) - 1);
				}
				result |= low << shift;
			}
			if ((last & 0x80) == 0)
			{
				break;
			}
			shift += 7;
			if (bytes >= max_bytes)
			{
				bad("signed LEB128 too long");
			}
		}
		u32 const encoded_bits{bytes * 7};
		if (bytes * 7 > max_bits)
		{
			u32 const start{(bytes - 1) * 7};
			u8 const payload{static_cast<u8>(last & 0x7F)};
			if (start < max_bits)
			{
				u32 const k{max_bits - start};
				u8 const sign_bit{static_cast<u8>((payload >> (k - 1)) & 1)};
				u8 const upper{static_cast<u8>(payload >> k)};
				u8 const expected{static_cast<u8>(sign_bit ? ((1u << (7 - k)) - 1u) : 0u)};
				if (upper != expected)
				{
					bad("signed LEB128 overflow");
				}
			}
			else
			{
				if (payload != 0 && payload != 0x7F)
				{
					bad("signed LEB128 overflow");
				}
			}
		}
		if ((last & 0x40) != 0 && encoded_bits < 64)
		{
			result |= (~static_cast<u64>(0)) << encoded_bits;
		}
		return static_cast<i64>(result);
	}

	u32 read_u32() throws
	{
		return static_cast<u32>(read_uleb(32));
	}

	u64 read_u64() throws
	{
		return read_uleb(64);
	}

	i32 read_s32() throws
	{
		return static_cast<i32>(read_sleb(32));
	}

	i64 read_s64() throws
	{
		return read_sleb(64);
	}

	i64 read_s33() throws
	{
		return read_sleb(33);
	}

	byte_reader sub(sz n) throws
	{
		if (n > remaining())
		{
			bad("section extends past end of file");
		}
		byte_reader r{data_.subspan_unchecked(pos_, n), base_offset_ + pos_};
		pos_ += n;
		return r;
	}

	void expect_end() const throws
	{
		if (pos_ != data_.size())
		{
			bad("trailing bytes in section");
		}
	}

private:
	::fast_io::span<char const> data_;
	sz pos_{};
	sz base_offset_;
};

valtype read_valtype(byte_reader &r) throws
{
	u8 const b{r.read_u8()};
	if (!is_valtype_byte(b))
	{
		fail_msg("unsupported or invalid value type", r.absolute() - 1);
	}
	return valtype_from_byte(b);
}

limits read_limits(byte_reader &r) throws
{
	u8 const flags{r.read_u8()};
	if (flags != 0 && flags != 1)
	{
		fail_msg("invalid limits flags", r.absolute() - 1);
	}
	limits lim{};
	lim.min = r.read_u32();
	if (flags == 1)
	{
		lim.has_max = true;
		lim.max = r.read_u32();
	}
	return lim;
}

vec<u8> read_name(byte_reader &r) throws
{
	u32 const len{r.read_u32()};
	if (len > r.remaining())
	{
		fail_msg("name length exceeds input", r.absolute());
	}
	auto p{r.read_bytes(static_cast<sz>(len))};
	vec<u8> out;
	out.reserve(static_cast<sz>(len));
	for (u32 i{}; i != len; ++i)
	{
		out.push_back(static_cast<u8>(p[i]));
	}
	return out;
}

const_expr read_const_expr(byte_reader &r) throws
{
	const_expr e{};
	bool got{};
	for (;;)
	{
		sz const op_off{r.absolute()};
		u8 const op{r.read_u8()};
		if (op == 0x0B)
		{
			if (!got)
			{
				fail_msg("empty constant expression", op_off);
			}
			return e;
		}
		if (got)
		{
			fail_msg("constant expression must contain exactly one instruction", op_off);
		}
		switch (op)
		{
		case 0x41:
		{
			i32 const v{r.read_s32()};
			e.type = valtype::i32;
			e.bits = static_cast<u64>(static_cast<u32>(v));
			got = true;
			break;
		}
		case 0x42:
		{
			i64 const v{r.read_s64()};
			e.type = valtype::i64;
			e.bits = static_cast<u64>(v);
			got = true;
			break;
		}
		case 0x43:
		{
			u32 const bits{r.read_fixed_u32()};
			e.type = valtype::f32;
			e.bits = static_cast<u64>(bits);
			got = true;
			break;
		}
		case 0x44:
		{
			u64 const bits{r.read_fixed_u64()};
			e.type = valtype::f64;
			e.bits = bits;
			got = true;
			break;
		}
		case 0x23:
		{
			e.is_global_get = true;
			e.global_index = r.read_u32();
			got = true;
			break;
		}
		default:
			fail_msg("unsupported instruction in constant expression", op_off);
		}
	}
}

void read_blocktype(byte_reader &r, instr &ins) throws
{
	ins.imm = r.read_s33();
}

void read_memarg(byte_reader &r, instr &ins) throws
{
	ins.a = r.read_u32(); // alignment exponent
	ins.offset = static_cast<u64>(r.read_u32());
}

instr read_instr(byte_reader &r) throws
{
	instr ins{};
	ins.src_offset = r.absolute();
	u8 const op{r.read_u8()};
	ins.op = static_cast<u16>(op);
	switch (op)
	{
	// control
	case 0x00:
	case 0x01:
	case 0x05:
	case 0x0B:
	case 0x0F:
	case 0x1A:
	case 0x1B:
		break;
	case 0x02:
	case 0x03:
	case 0x04:
		read_blocktype(r, ins);
		break;
	case 0x0C:
	case 0x0D:
		ins.a = r.read_u32();
		break;
	case 0x0E:
	{
		u32 const count{r.read_u32()};
		if (count > r.remaining())
		{
			fail_msg("br_table target count exceeds input", r.absolute());
		}
		ins.labels.reserve(static_cast<sz>(count) + 1u);
		for (u32 i{}; i != count; ++i)
		{
			ins.labels.push_back(r.read_u32());
		}
		ins.a = r.read_u32(); // default target
		break;
	}
	case 0x10:
		ins.a = r.read_u32();
		break;
	case 0x11:
		ins.a = r.read_u32();
		ins.b = r.read_u32();
		break;
	// variables
	case 0x20:
	case 0x21:
	case 0x22:
	case 0x23:
	case 0x24:
		ins.a = r.read_u32();
		break;
	// memory
	case 0x28:
	case 0x29:
	case 0x2A:
	case 0x2B:
	case 0x2C:
	case 0x2D:
	case 0x2E:
	case 0x2F:
	case 0x30:
	case 0x31:
	case 0x32:
	case 0x33:
	case 0x34:
	case 0x35:
	case 0x36:
	case 0x37:
	case 0x38:
	case 0x39:
	case 0x3A:
	case 0x3B:
	case 0x3C:
	case 0x3D:
	case 0x3E:
		read_memarg(r, ins);
		break;
	case 0x3F:
	case 0x40:
		ins.a = r.read_u32();
		break;
	// constants
	case 0x41:
		ins.imm = static_cast<i64>(r.read_s32());
		break;
	case 0x42:
		ins.imm = r.read_s64();
		break;
	case 0x43:
		ins.imm = static_cast<i64>(static_cast<u64>(r.read_fixed_u32()));
		break;
	case 0x44:
		ins.imm = static_cast<i64>(r.read_fixed_u64());
		break;
	default:
		if (op == 0xFD)
		{
			u32 const sub{r.read_u32()};
			if (sub > 0xFFu)
			{
				fail(::fast_io::concat_fast_io("unsupported opcode 0xfd prefix subopcode ", sub), ins.src_offset);
			}
			ins.op = static_cast<u16>(0xFD00u + sub);
			switch (sub)
			{
			case 0x00:
			case 0x01:
			case 0x02:
			case 0x03:
			case 0x04:
			case 0x05:
			case 0x06:
			case 0x07:
			case 0x08:
			case 0x09:
			case 0x0A:
			case 0x0B:
			case 0x5C:
			case 0x5D:
				read_memarg(r, ins);
				break;
			case 0x0C:
			case 0x0D:
			{
				auto p{r.read_bytes(16)};
				for (sz i{}; i != 16; ++i)
				{
					ins.simd[i] = static_cast<u8>(p[i]);
				}
				break;
			}
			case 0x54:
			case 0x55:
			case 0x56:
			case 0x57:
			case 0x58:
			case 0x59:
			case 0x5A:
			case 0x5B:
				read_memarg(r, ins);
				ins.c = r.read_u8();
				break;
			case 0x0E:
			case 0x0F:
			case 0x10:
			case 0x11:
			case 0x12:
			case 0x13:
			case 0x14:
				break;
			default:
				if (sub >= 0x15u && sub <= 0x22u)
				{
					ins.c = r.read_u8();
				}
				else if (sub >= 0x23u && sub <= 0x53u)
				{
					// no immediates
				}
				else if (sub >= 0x5Eu && sub <= 0xFFu)
				{
					// no immediates
				}
				else
				{
					fail(::fast_io::concat_fast_io("unsupported opcode 0xfd prefix subopcode ", sub), ins.src_offset);
				}
				break;
			}
			return ins;
		}
		if (op == 0xFC)
		{
			u32 const sub{r.read_u32()};
			bool const is_memtag{(sub >= 32u && sub <= 47u) ||
								 sub == 51u || (sub >= 54u && sub <= 56u)};
			if (sub <= 11u || (sub >= 19u && sub <= 22u) || is_memtag)
			{
				ins.op = static_cast<u16>(0xFC00u + sub);
				if (is_memtag)
				{
					ins.a = r.read_u32();
					break;
				}
				switch (sub)
				{
				case 8: // memory.init dataidx memidx
					ins.a = r.read_u32();
					ins.b = r.read_u32();
					break;
				case 9: // data.drop dataidx
					ins.a = r.read_u32();
					break;
				case 10: // memory.copy dstmem srcmem
					ins.a = r.read_u32();
					ins.b = r.read_u32();
					break;
				case 11: // memory.fill memidx
					ins.a = r.read_u32();
					break;
				default:
					break;
				}
				break;
			}
			fail(::fast_io::concat_fast_io("unsupported opcode 0xfc prefix subopcode ", sub), ins.src_offset);
		}
		if ((op >= 0x45 && op <= 0xBF) || (op >= 0xC0 && op <= 0xC4))
		{
			break; // no immediates
		}
		fail(::fast_io::concat_fast_io("unsupported opcode 0x", static_cast<u32>(op)), ins.src_offset);
	}
	return ins;
}

void parse_type_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("type count exceeds section size", r.absolute());
	}
	mod.types.reserve(static_cast<sz>(count));
	for (u32 i{}; i != count; ++i)
	{
		sz const off{r.absolute()};
		u8 const tag{r.read_u8()};
		if (tag != 0x60)
		{
			fail_msg("invalid function type tag", off);
		}
		functype ft{};
		u32 const pc{r.read_u32()};
		if (pc > r.remaining())
		{
			fail_msg("parameter count exceeds section size", r.absolute());
		}
		ft.params.reserve(static_cast<sz>(pc));
		for (u32 j{}; j != pc; ++j)
		{
			ft.params.push_back(read_valtype(r));
		}
		u32 const rc{r.read_u32()};
		if (rc > r.remaining())
		{
			fail_msg("result count exceeds section size", r.absolute());
		}
		ft.results.reserve(static_cast<sz>(rc));
		for (u32 j{}; j != rc; ++j)
		{
			ft.results.push_back(read_valtype(r));
		}
		mod.types.push_back(ft);
	}
}

void parse_import_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("import count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		import_entry e{};
		e.module_name = read_name(r);
		e.field_name = read_name(r);
		sz const kind_off{r.absolute()};
		u8 const kind{r.read_u8()};
		u32 const import_index{static_cast<u32>(mod.imports.size())};
		switch (kind)
		{
		case 0:
			e.kind = import_kind::func;
			e.type_index = r.read_u32();
			mod.func_type_indices.push_back(e.type_index);
			++mod.imported_func_count;
			break;
		case 1:
		{
			e.kind = import_kind::table;
			sz const elem_off{r.absolute()};
			u8 const elemtype{r.read_u8()};
			if (elemtype != 0x70)
			{
				fail_msg("unsupported table element type", elem_off);
			}
			e.lim = read_limits(r);
			table_desc td{};
			td.lim = e.lim;
			td.imported = true;
			td.import_index = import_index;
			mod.tables.push_back(td);
			++mod.imported_table_count;
			break;
		}
		case 2:
		{
			e.kind = import_kind::memory;
			e.lim = read_limits(r);
			memory_desc md{};
			md.lim = e.lim;
			md.imported = true;
			md.import_index = import_index;
			mod.memories.push_back(md);
			++mod.imported_memory_count;
			break;
		}
		case 3:
		{
			e.kind = import_kind::global;
			e.global_type = read_valtype(r);
			sz const mut_off{r.absolute()};
			u8 const m{r.read_u8()};
			if (m != 0 && m != 1)
			{
				fail_msg("invalid global mutability", mut_off);
			}
			e.global_mutable = (m == 1);
			global_desc gd{};
			gd.type = e.global_type;
			gd.mut = e.global_mutable;
			gd.imported = true;
			gd.import_index = import_index;
			mod.globals.push_back(gd);
			++mod.imported_global_count;
			break;
		}
		default:
			fail_msg("invalid import kind", kind_off);
		}
		mod.imports.push_back(e);
	}
}

void parse_function_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("function count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		mod.func_type_indices.push_back(r.read_u32());
	}
}

void parse_table_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("table count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		sz const elem_off{r.absolute()};
		u8 const elemtype{r.read_u8()};
		if (elemtype != 0x70)
		{
			fail_msg("unsupported table element type", elem_off);
		}
		table_desc td{};
		td.lim = read_limits(r);
		mod.tables.push_back(td);
	}
}

void parse_memory_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("memory count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		memory_desc md{};
		md.lim = read_limits(r);
		mod.memories.push_back(md);
	}
}

void parse_global_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("global count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		global_desc gd{};
		gd.type = read_valtype(r);
		sz const mut_off{r.absolute()};
		u8 const m{r.read_u8()};
		if (m != 0 && m != 1)
		{
			fail_msg("invalid global mutability", mut_off);
		}
		gd.mut = (m == 1);
		gd.init = read_const_expr(r);
		mod.globals.push_back(gd);
	}
}

void parse_export_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("export count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		export_entry e{};
		e.name = read_name(r);
		sz const kind_off{r.absolute()};
		u8 const kind{r.read_u8()};
		switch (kind)
		{
		case 0:
			e.kind = export_kind::func;
			break;
		case 1:
			e.kind = export_kind::table;
			break;
		case 2:
			e.kind = export_kind::memory;
			break;
		case 3:
			e.kind = export_kind::global;
			break;
		default:
			fail_msg("invalid export kind", kind_off);
		}
		e.index = r.read_u32();
		mod.exports.push_back(e);
	}
}

void parse_element_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("element segment count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		elem_segment seg{};
		seg.table_index = r.read_u32();
		seg.offset = read_const_expr(r);
		u32 const n{r.read_u32()};
		if (n > r.remaining())
		{
			fail_msg("element function count exceeds section size", r.absolute());
		}
		seg.func_indices.reserve(static_cast<sz>(n));
		for (u32 j{}; j != n; ++j)
		{
			seg.func_indices.push_back(r.read_u32());
		}
		mod.elems.push_back(seg);
	}
}

void parse_code_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("code body count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		sz const body_size_off{r.absolute()};
		u32 const body_size{r.read_u32()};
		byte_reader body{r.sub(static_cast<sz>(body_size))};
		func_body fb{};
		fb.body_offset = body.absolute();
		u32 const local_group_count{body.read_u32()};
		if (local_group_count > body.remaining())
		{
			fail_msg("local group count exceeds body size", body.absolute());
		}
		u64 total_locals{};
		for (u32 j{}; j != local_group_count; ++j)
		{
			local_decl ld{};
			ld.count = body.read_u32();
			ld.type = read_valtype(body);
			total_locals += static_cast<u64>(ld.count);
			if (total_locals > 1000000u)
			{
				fail_msg("too many locals", body.absolute());
			}
			fb.locals.push_back(ld);
		}
		while (body.remaining() > 0)
		{
			fb.code.push_back(read_instr(body));
		}
		if (fb.code.size() == 0 || fb.code.back().op != 0x0B)
		{
			fail_msg("function body does not end with end", body_size_off);
		}
		mod.bodies.push_back(fb);
	}
}

bool name_equals(::fast_io::span<char const> name, ::fast_io::string_view expected) noexcept
{
	if (name.size() != expected.size())
	{
		return false;
	}
	for (sz i{}, n{name.size()}; i != n; ++i)
	{
		if (name[i] != expected[i])
		{
			return false;
		}
	}
	return true;
}

void parse_custom_section(byte_reader &r, wasm_module &mod) throws
{
	sz const name_off{r.absolute()};
	u32 const name_len{r.read_u32()};
	if (name_len > r.remaining())
	{
		fail_msg("custom section name exceeds section size", name_off);
	}
	auto const name{r.read_bytes(static_cast<sz>(name_len))};
	if (name_equals(name, "memtag.globals"))
	{
		sz const payload_off{r.absolute()};
		u32 const version{r.read_u32()};
		if (version != 1)
		{
			fail_msg("unsupported memtag.globals version", payload_off);
		}
		u32 const count{r.read_u32()};
		if (count > r.remaining())
		{
			fail_msg("memtag.globals count exceeds section size", r.absolute());
		}
		mod.memtag_globals.reserve(mod.memtag_globals.size() + static_cast<sz>(count));
		for (u32 i{}, n{count}; i != n; ++i)
		{
			memtag_global_range range{};
			range.address = r.read_u32();
			range.size = r.read_u32();
			mod.memtag_globals.push_back(range);
		}
	}
	r.skip(r.remaining());
}

void parse_data_section(byte_reader &r, wasm_module &mod) throws
{
	u32 const count{r.read_u32()};
	if (count > r.remaining())
	{
		fail_msg("data segment count exceeds section size", r.absolute());
	}
	for (u32 i{}; i != count; ++i)
	{
		data_segment seg{};
		sz const flags_off{r.absolute()};
		u32 const flags{r.read_u32()};
		if (flags == 1u)
		{
			seg.passive = true;
		}
		else if (flags == 2u)
		{
			seg.memory_index = r.read_u32();
			seg.offset = read_const_expr(r);
		}
		else if (flags == 0u)
		{
			seg.memory_index = 0;
			seg.offset = read_const_expr(r);
		}
		else
		{
			fail_msg("invalid data segment flags", flags_off);
		}
		u32 const len{r.read_u32()};
		if (len > r.remaining())
		{
			fail_msg("data segment length exceeds section size", r.absolute());
		}
		auto p{r.read_bytes(static_cast<sz>(len))};
		seg.bytes.reserve(static_cast<sz>(len));
		for (u32 j{}; j != len; ++j)
		{
			seg.bytes.push_back(static_cast<u8>(p[j]));
		}
		mod.data.push_back(seg);
	}
}

} // namespace

wasm_module parse_wasm(::fast_io::span<char const> data, str const &filename) throws
{
	sz const size{data.size()};
	g_diag.file = filename;
	g_diag.active = false;
	g_diag.offset = 0;
	g_diag.message.clear();
	if (size < 8)
	{
		fail_msg("file is too small to be a WebAssembly module", 0);
	}
	byte_reader r{data, 0};
	auto magic{r.read_bytes(4)};
	if (static_cast<u8>(magic.front()) != 0x00 || static_cast<u8>(magic[1]) != 0x61 ||
		static_cast<u8>(magic[2]) != 0x73 || static_cast<u8>(magic.back()) != 0x6D)
	{
		fail_msg("invalid WebAssembly magic", 0);
	}
	u32 const version{r.read_fixed_u32()};
	if (version != 1)
	{
		fail_msg("unsupported WebAssembly version", 4);
	}

	wasm_module mod{};
	u8 last_section_rank{};
	bool has_function_section{};
	bool has_code_section{};
	u32 function_section_count{};
	while (r.remaining() > 0)
	{
		sz const sec_off{r.absolute()};
		u8 const id{r.read_u8()};
		u32 const sec_size{r.read_u32()};
		byte_reader sec{r.sub(static_cast<sz>(sec_size))};
		if (id != 0)
		{
			if (id > 12)
			{
				fail(::fast_io::concat_fast_io("unsupported section id ", static_cast<u32>(id)), sec_off);
			}
			u8 const rank{static_cast<u8>(id == 12 ? 10 : (id == 10 ? 11 : (id == 11 ? 12 : id)))};
			if (rank <= last_section_rank)
			{
				fail_msg("section out of order or duplicated", sec_off);
			}
			last_section_rank = rank;
		}
		switch (id)
		{
		case 0:
			parse_custom_section(sec, mod);
			break;
		case 1:
			parse_type_section(sec, mod);
			break;
		case 2:
			parse_import_section(sec, mod);
			break;
		case 3:
			parse_function_section(sec, mod);
			has_function_section = true;
			function_section_count = static_cast<u32>(mod.func_type_indices.size()) - mod.imported_func_count;
			break;
		case 4:
			parse_table_section(sec, mod);
			break;
		case 5:
			parse_memory_section(sec, mod);
			break;
		case 6:
			parse_global_section(sec, mod);
			break;
		case 7:
			parse_export_section(sec, mod);
			break;
		case 8:
		{
			if (mod.has_start)
			{
				fail_msg("duplicate start section", sec_off);
			}
			mod.has_start = true;
			mod.start_index = sec.read_u32();
			break;
		}
		case 9:
			parse_element_section(sec, mod);
			break;
		case 10:
			has_code_section = true;
			parse_code_section(sec, mod);
			break;
		case 11:
			parse_data_section(sec, mod);
			break;
		case 12:
			mod.has_data_count = true;
			mod.data_count = sec.read_u32();
			break;
		default:
			break;
		}
		sec.expect_end();
	}
	if (has_function_section != has_code_section)
	{
		fail_msg("function and code sections must both be present or both absent", size);
	}
	if (mod.bodies.size() != static_cast<sz>(function_section_count))
	{
		fail_msg("function and code section counts differ", size);
	}
	validate_module(mod, filename);
	return mod;
}

} // namespace wowcc::wasm2lua

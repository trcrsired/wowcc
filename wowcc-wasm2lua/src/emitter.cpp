#include "internal.h"
#include "runtime.h"

namespace wowcc::wasm2lua
{

namespace
{

constexpr u32 REG_LOCAL_LIMIT = 160;

struct lua_block
{
	str code;
	bool terminated{};
};

struct stack_val
{
	valtype type{};
	u32 reg{};
	bool unknown{};
};

struct ctrl_frame
{
	bool is_function{};
	bool is_loop{};
	bool is_if{};
	bool has_else{};
	bool emit_active{};
	vec<valtype> start_types;
	vec<valtype> end_types;
	sz height{};
	bool unreachable{};
	vec<u32> param_regs;
	vec<u32> result_regs;
	u32 loop_start{};
	u32 join_block{};
	u32 else_block{};
};

void append_reg(str &out, u32 id)
{
	if (id < REG_LOCAL_LIMIT)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "v", id);
	}
	else
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "spill[", id - REG_LOCAL_LIMIT + 1u, "]");
	}
}

class function_lowerer
{
public:
	function_lowerer(wasm_module const &mod, u32 func_index, sz file_size, vec<u32> const &canon) throws
		: mod_(mod),
		  func_index_(func_index),
		  file_size_(file_size),
		  canon_(canon)
	{
		(void)file_size_;
		if (func_index_ < mod_.imported_func_count)
		{
			fail_msg("internal error: lowering an imported function", 0);
		}
		sz const body_index{static_cast<sz>(func_index_ - mod_.imported_func_count)};
		if (body_index >= mod_.bodies.size())
		{
			fail_msg("function body missing", 0);
		}
		body_ = &mod_.bodies[body_index];
		ft_ = mod_.types[mod_.func_type_indices[func_index_]];
		if (ft_.params.size() > REG_LOCAL_LIMIT)
		{
			fail_msg("too many function parameters for Lua 5.1", body_->body_offset);
		}
		locals_ = ft_.params;
		for (sz i{}, n{body_->locals.size()}; i != n; ++i)
		{
			local_decl const &ld{body_->locals[i]};
			for (u32 j{}, m{ld.count}; j != m; ++j)
			{
				locals_.push_back(ld.type);
			}
		}
		if (locals_.size() > 200000u)
		{
			fail_msg("too many locals", body_->body_offset);
		}
		blocks_.push_back(lua_block{});
		cur_ = 0;
		next_vreg_ = static_cast<u32>(locals_.size());

		ctrl_frame ff{};
		ff.is_function = true;
		ff.emit_active = true;
		ff.end_types = ft_.results;
		ff.height = 0;
		ctrl_.push_back(ff);

		for (sz i{ft_.params.size()}, n{locals_.size()}; i != n; ++i)
		{
			u32 const dst{static_cast<u32>(i)};
			if (locals_[i] == valtype::i64)
			{
				str line;
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64(0, 0)");
				emit_line(line);
			}
			else
			{
				str line;
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = 0");
				emit_line(line);
			}
		}
	}

	void run() throws
	{
		for (sz ip{}, n{body_->code.size()}; ip != n; ++ip)
		{
			instr const &ins{body_->code[ip]};
			if (ctrl_.size() == 0)
			{
				fail_msg("instruction after function end", ins.src_offset);
			}
			handle_instruction(ins);
		}
		if (ctrl_.size() != 0)
		{
			fail_msg("function body is missing end", body_->body_offset);
		}
		if (cur_ != -1)
		{
			fail_msg("internal error: unterminated current block", body_->body_offset);
		}
	}

	u32 max_vreg() const noexcept
	{
		return next_vreg_;
	}

	u32 param_count() const noexcept
	{
		return static_cast<u32>(ft_.params.size());
	}

	str render() throws
	{
		str out;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tF[", func_index_, "] = function(");
		for (sz i{}, n{ft_.params.size()}; i != n; ++i)
		{
			if (i != 0)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ", ");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "v", static_cast<u32>(i));
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ")\n");
		u32 const limit{next_vreg_ < REG_LOCAL_LIMIT ? next_vreg_ : REG_LOCAL_LIMIT};
		if (limit > ft_.params.size())
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tlocal ");
			bool first{true};
			for (u32 i{static_cast<u32>(ft_.params.size())}, n{limit}; i != n; ++i)
			{
				if (!first)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ", ");
				}
				first = false;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "v", i);
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
		}
		if (next_vreg_ > REG_LOCAL_LIMIT)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tlocal spill = {}\n");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tlocal pc = 0\n", "\t\twhile true do\n");
		for (sz bi{}, n{blocks_.size()}; bi != n; ++bi)
		{
			if (bi == 0)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t\tif pc == 0 then\n");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t\telseif pc == ", static_cast<u32>(bi), " then\n");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, blocks_[bi].code);
			if (!blocks_[bi].terminated)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t\t\terror(\"invalid state\", 0)\n");
			}
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t\telse\n\t\t\t\terror(\"invalid state\", 0)\n\t\t\tend\n\t\tend\n\tend\n");
		return out;
	}

private:
	void emit_line(str const &line) throws
	{
		if (cur_ == -1)
		{
			return;
		}
		::fast_io::io::print(
			::fast_io::ostring_ref_fast_io{__builtin_addressof(blocks_[static_cast<sz>(cur_)].code)}, "\t\t\t\t",
			line, "\n");
	}

	void terminate_line(str const &line) throws
	{
		if (cur_ == -1)
		{
			return;
		}
		emit_line(line);
		blocks_[static_cast<sz>(cur_)].terminated = true;
		cur_ = -1;
	}

	u32 new_block()
	{
		blocks_.push_back(lua_block{});
		return static_cast<u32>(blocks_.size() - 1);
	}

	u32 alloc_reg() noexcept
	{
		return next_vreg_++;
	}

	ctrl_frame &cur_ctrl() throws
	{
		if (ctrl_.size() == 0)
		{
			fail_msg("control stack underflow", body_->body_offset);
		}
		return ctrl_[ctrl_.size() - 1];
	}

	void pop_any(sz off, stack_val &out) throws
	{
		ctrl_frame &f{cur_ctrl()};
		if (stack_.size() == f.height && f.unreachable)
		{
			out = stack_val{valtype::i32, 0, true};
			return;
		}
		if (stack_.size() <= f.height)
		{
			fail_msg("operand stack underflow", off);
		}
		out = stack_.back();
		stack_.pop_back();
	}

	void pop_expect(valtype t, sz off, stack_val &out) throws
	{
		pop_any(off, out);
		if (!out.unknown && out.type != t)
		{
			fail_msg("type mismatch in function body", off);
		}
		out.type = t;
	}

	void push_val(valtype t, u32 reg) throws
	{
		if (stack_.size() > 1000000u)
		{
			fail_msg("operand stack too deep", body_->body_offset);
		}
		stack_.push_back(stack_val{t, reg, false});
	}

	void truncate_stack(sz height) noexcept
	{
		while (stack_.size() > height)
		{
			stack_.pop_back();
		}
	}

	void mark_unreachable() noexcept
	{
		if (ctrl_.size() != 0)
		{
			ctrl_frame &f{ctrl_.back()};
			f.unreachable = true;
			truncate_stack(f.height);
		}
	}

	void resolve_blocktype(i64 imm, vec<valtype> &params, vec<valtype> &results, sz off) throws
	{
		if (imm == -64)
		{
			return;
		}
		if (imm == -1)
		{
			results.push_back(valtype::i32);
			return;
		}
		if (imm == -2)
		{
			results.push_back(valtype::i64);
			return;
		}
		if (imm == -3)
		{
			results.push_back(valtype::f32);
			return;
		}
		if (imm == -4)
		{
			results.push_back(valtype::f64);
			return;
		}
		if (imm >= 0)
		{
			u64 const idx{static_cast<u64>(imm)};
			if (idx >= mod_.types.size())
			{
				fail_msg("block type index out of range", off);
			}
			functype const &ft{mod_.types[static_cast<sz>(idx)]};
			for (valtype t : ft.params)
			{
				params.push_back(t);
			}
			for (valtype t : ft.results)
			{
				results.push_back(t);
			}
			return;
		}
		fail_msg("invalid block type", off);
	}

	void pop_start_types(vec<valtype> const &types, vec<u32> &out_regs, sz off) throws
	{
		out_regs.resize(types.size());
		for (sz i{types.size()}; i--;)
		{
			stack_val v;
			pop_expect(types[i], off, v);
			out_regs[i] = v.reg;
		}
	}

	void pop_end_types(ctrl_frame const &f, vec<u32> &out_regs, sz off) throws
	{
		out_regs.resize(f.end_types.size());
		for (sz i{f.end_types.size()}; i--;)
		{
			stack_val v;
			pop_expect(f.end_types[i], off, v);
			out_regs[i] = v.reg;
		}
		if (stack_.size() != f.height)
		{
			fail_msg("type mismatch at block end: extra operands on stack", off);
		}
	}

	str branch_lines(ctrl_frame const &target, vec<u32> const &regs) throws
	{
		str out;
		if (target.is_function)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "return");
			for (sz i{}, n{regs.size()}; i != n; ++i)
			{
				if (i == 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " ");
				}
				else
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ", ");
				}
				append_reg(out, regs[i]);
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
			return out;
		}
		vec<u32> const &dsts{target.is_loop ? target.param_regs : target.result_regs};
		for (sz i{}, n{regs.size() < dsts.size() ? regs.size() : dsts.size()}; i != n; ++i)
		{
			if (dsts[i] != regs[i])
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "  ");
				append_reg(out, dsts[i]);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " = ");
				append_reg(out, regs[i]);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
			}
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "  pc = ", target.is_loop ? target.loop_start : target.join_block, "\n");
		return out;
	}

	void terminate_jump(u32 target) throws
	{
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "pc = ", target);
		terminate_line(line);
	}

	void emit_return_values(vec<u32> const &regs) throws
	{
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "return");
		for (sz i{}, n{regs.size()}; i != n; ++i)
		{
			if (i == 0)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			}
			append_reg(line, regs[i]);
		}
		terminate_line(line);
	}

	void emit_copy_to(str &out, u32 dst, u32 src, ::fast_io::string_view indent) throws
	{
		if (dst == src)
		{
			return;
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, indent);
		append_reg(out, dst);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " = ");
		append_reg(out, src);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
	}

	void handle_instruction(instr const &ins) throws
	{
		switch (ins.op)
		{
		case 0x00: // unreachable
		{
			if (cur_ != -1)
			{
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W.trap(\"unreachable\")");
				terminate_line(line);
			}
			mark_unreachable();
			return;
		}
		case 0x01: // nop
			return;
		case 0x02: // block
		case 0x03: // loop
			handle_block(ins, ins.op == 0x03);
			return;
		case 0x04: // if
			handle_if(ins);
			return;
		case 0x05: // else
			handle_else(ins);
			return;
		case 0x0B: // end
			handle_end(ins);
			return;
		case 0x0C: // br
		case 0x0D: // br_if
			handle_br(ins, ins.op == 0x0D);
			return;
		case 0x0E: // br_table
			handle_br_table(ins);
			return;
		case 0x0F: // return
			handle_return(ins);
			return;
		case 0x10: // call
			handle_call(ins);
			return;
		case 0x11: // call_indirect
			handle_call_indirect(ins);
			return;
		case 0x1A: // drop
		{
			stack_val dropped;
			pop_any(ins.src_offset, dropped);
			(void)dropped;
			return;
		}
		case 0x1B: // select
			handle_select(ins);
			return;
		case 0x20: // local.get
			handle_local_get(ins);
			return;
		case 0x21: // local.set
		case 0x22: // local.tee
			handle_local_set(ins, ins.op == 0x22);
			return;
		case 0x23: // global.get
			handle_global_get(ins);
			return;
		case 0x24: // global.set
			handle_global_set(ins);
			return;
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
			handle_load(ins);
			return;
		case 0x36:
		case 0x37:
		case 0x38:
		case 0x39:
		case 0x3A:
		case 0x3B:
		case 0x3C:
		case 0x3D:
		case 0x3E:
			handle_store(ins);
			return;
		case 0x3F: // memory.size
		case 0x40: // memory.grow
			handle_memory_op(ins);
			return;
		case 0x41: // i32.const
		{
			u32 const dst{alloc_reg()};
			str line;
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ", static_cast<i32>(static_cast<u32>(ins.imm)));
			emit_line(line);
			push_val(valtype::i32, dst);
			return;
		}
		case 0x42: // i64.const
		{
			u64 const bits{static_cast<u64>(ins.imm)};
			u32 const lo{static_cast<u32>(bits & 0xFFFFFFFFull)};
			u32 const hi{static_cast<u32>((bits >> 32) & 0xFFFFFFFFull)};
			u32 const dst{alloc_reg()};
			str line;
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64(", lo, ", ", hi, ")");
			emit_line(line);
			push_val(valtype::i64, dst);
			return;
		}
		case 0x43: // f32.const
		{
			u32 const bits{static_cast<u32>(static_cast<u64>(ins.imm))};
			u32 const dst{alloc_reg()};
			str line;
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32_from_bits(", bits, ")");
			emit_line(line);
			push_val(valtype::f32, dst);
			return;
		}
		case 0x44: // f64.const
		{
			u64 const bits{static_cast<u64>(ins.imm)};
			u32 const lo{static_cast<u32>(bits & 0xFFFFFFFFull)};
			u32 const hi{static_cast<u32>((bits >> 32) & 0xFFFFFFFFull)};
			u32 const dst{alloc_reg()};
			str line;
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f64_from_bits(", lo, ", ", hi, ")");
			emit_line(line);
			push_val(valtype::f64, dst);
			return;
		}
		default:
			handle_numeric(ins);
			return;
		}
	}

	void handle_block(instr const &ins, bool is_loop) throws
	{
		vec<valtype> params;
		vec<valtype> results;
		resolve_blocktype(ins.imm, params, results, ins.src_offset);
		vec<u32> in_regs;
		pop_start_types(params, in_regs, ins.src_offset);
		sz const height{stack_.size()};

		ctrl_frame f{};
		f.is_loop = is_loop;
		f.emit_active = (cur_ != -1);
		f.start_types = params;
		f.end_types = results;
		f.height = height;
		f.param_regs.resize(params.size());
		for (sz i{}, n{params.size()}; i != n; ++i)
		{
			f.param_regs[i] = alloc_reg();
			if (cur_ != -1)
			{
				str line;
				append_reg(line, f.param_regs[i]);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, in_regs[i]);
				emit_line(line);
			}
		}
		for (sz i{}, n{params.size()}; i != n; ++i)
		{
			push_val(params[i], f.param_regs[i]);
		}
		f.result_regs.resize(results.size());
		for (sz i{}, n{results.size()}; i != n; ++i)
		{
			f.result_regs[i] = alloc_reg();
		}
		f.join_block = new_block();
		if (is_loop)
		{
			f.loop_start = new_block();
			if (cur_ != -1)
			{
				terminate_jump(f.loop_start);
				cur_ = static_cast<i32>(f.loop_start);
			}
		}
		ctrl_.push_back(f);
	}

	void handle_if(instr const &ins) throws
	{
		vec<valtype> params;
		vec<valtype> results;
		resolve_blocktype(ins.imm, params, results, ins.src_offset);
		stack_val cond;
		pop_expect(valtype::i32, ins.src_offset, cond);
		vec<u32> in_regs;
		pop_start_types(params, in_regs, ins.src_offset);
		sz const height{stack_.size()};

		ctrl_frame f{};
		f.is_if = true;
		f.emit_active = (cur_ != -1);
		f.start_types = params;
		f.end_types = results;
		f.height = height;
		f.param_regs.resize(params.size());
		for (sz i{}, n{params.size()}; i != n; ++i)
		{
			f.param_regs[i] = alloc_reg();
			if (cur_ != -1)
			{
				str line;
				append_reg(line, f.param_regs[i]);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, in_regs[i]);
				emit_line(line);
			}
		}
		for (sz i{}, n{params.size()}; i != n; ++i)
		{
			push_val(params[i], f.param_regs[i]);
		}
		f.result_regs.resize(results.size());
		for (sz i{}, n{results.size()}; i != n; ++i)
		{
			f.result_regs[i] = alloc_reg();
		}
		u32 const then_block{new_block()};
		f.else_block = new_block();
		f.join_block = new_block();
		if (f.emit_active)
		{
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
			append_reg(line, cond.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ~= 0 then\n  pc = ", then_block, "\nelse\n  pc = ", f.else_block, "\nend");
			terminate_line(line);
			cur_ = static_cast<i32>(then_block);
		}
		ctrl_.push_back(f);
	}

	void handle_else(instr const &ins) throws
	{
		if (ctrl_.size() <= 1)
		{
			fail_msg("else outside of if", ins.src_offset);
		}
		ctrl_frame &f{ctrl_.back()};
		if (!f.is_if || f.has_else)
		{
			fail_msg("unexpected else", ins.src_offset);
		}
		vec<u32> regs;
		pop_end_types(f, regs, ins.src_offset);
		if (cur_ != -1 && f.emit_active)
		{
			for (sz i{}, n{regs.size()}; i != n; ++i)
			{
				str line;
				append_reg(line, f.result_regs[i]);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, regs[i]);
				emit_line(line);
			}
			terminate_jump(f.join_block);
		}
		else if (cur_ != -1)
		{
			cur_ = -1;
		}
		truncate_stack(f.height);
		for (sz i{}, n{f.start_types.size()}; i != n; ++i)
		{
			push_val(f.start_types[i], f.param_regs[i]);
		}
		f.unreachable = false;
		f.has_else = true;
		cur_ = f.emit_active ? static_cast<i32>(f.else_block) : -1;
	}

	void handle_end(instr const &ins) throws
	{
		if (ctrl_.size() == 0)
		{
			fail_msg("unexpected end", ins.src_offset);
		}
		ctrl_frame f{ctrl_.back()};
		vec<u32> regs;
		pop_end_types(f, regs, ins.src_offset);
		if (f.is_function)
		{
			if (cur_ != -1)
			{
				emit_return_values(regs);
			}
			if (ctrl_.size() != 1)
			{
				fail_msg("internal error: function frame not at bottom", ins.src_offset);
			}
			ctrl_.pop_back();
			cur_ = -1;
			return;
		}
		if (f.is_if)
		{
			if (!f.has_else)
			{
				if (f.start_types.size() != f.end_types.size())
				{
					fail_msg("if without else has mismatched block type", ins.src_offset);
				}
				for (sz i{}, n{f.start_types.size()}; i != n; ++i)
				{
					if (f.start_types[i] != f.end_types[i])
					{
						fail_msg("if without else has mismatched block type", ins.src_offset);
					}
				}
				if (f.emit_active)
				{
					// Terminate the implicit else branch with the block parameters.
					::fast_io::io::print(
						::fast_io::ostring_ref_fast_io{__builtin_addressof(blocks_[f.else_block].code)}, "\t\t\t\t");
					for (sz i{}, n{f.result_regs.size()}; i != n; ++i)
					{
						if (f.result_regs[i] != f.param_regs[i])
						{
							append_reg(blocks_[f.else_block].code, f.result_regs[i]);
							::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(blocks_[f.else_block].code)}, " = ");
							append_reg(blocks_[f.else_block].code, f.param_regs[i]);
							::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(blocks_[f.else_block].code)}, "; ");
						}
					}
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(blocks_[f.else_block].code)}, "pc = ", f.join_block, "\n");
					blocks_[f.else_block].terminated = true;
				}
			}
		}
		if (cur_ != -1 && f.emit_active)
		{
			for (sz i{}, n{regs.size()}; i != n; ++i)
			{
				str line;
				append_reg(line, f.result_regs[i]);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, regs[i]);
				emit_line(line);
			}
			terminate_jump(f.join_block);
		}
		truncate_stack(f.height);
		ctrl_.pop_back();
		for (sz i{}, n{f.end_types.size()}; i != n; ++i)
		{
			push_val(f.end_types[i], f.result_regs[i]);
		}
		cur_ = f.emit_active ? static_cast<i32>(f.join_block) : -1;
	}

	void handle_br(instr const &ins, bool conditional) throws
	{
		stack_val cond{};
		if (conditional)
		{
			pop_expect(valtype::i32, ins.src_offset, cond);
		}
		if (ins.a >= ctrl_.size())
		{
			fail_msg("branch depth out of range", ins.src_offset);
		}
		ctrl_frame const &target{ctrl_[ctrl_.size() - 1 - ins.a]};
		vec<valtype> const &label_types{target.is_loop ? target.start_types : target.end_types};
		vec<u32> regs(label_types.size());
		if (conditional)
		{
			// Check and collect the values without consuming them on the fallthrough path.
			for (sz i{label_types.size()}; i--;)
			{
				stack_val v;
				pop_expect(label_types[i], ins.src_offset, v);
				regs[i] = v.reg;
			}
			for (sz i{}, n{regs.size()}; i != n; ++i)
			{
				stack_.push_back(stack_val{label_types[i], regs[i], false});
			}
		}
		else
		{
			for (sz i{label_types.size()}; i--;)
			{
				stack_val v;
				pop_expect(label_types[i], ins.src_offset, v);
				regs[i] = v.reg;
			}
		}
		if (conditional)
		{
			if (cur_ != -1)
			{
				ctrl_frame const &curf{ctrl_.back()};
				u32 const cont_block{new_block()};
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
				append_reg(line, cond.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ~= 0 then\n");
				str bl{branch_lines(target, regs)};
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, bl, "else\n  pc = ", cont_block, "\nend");
				(void)curf;
				terminate_line(line);
				cur_ = static_cast<i32>(cont_block);
			}
			return;
		}
		if (cur_ != -1)
		{
			terminate_line(branch_lines(target, regs));
		}
		mark_unreachable();
	}

	void handle_br_table(instr const &ins) throws
	{
		stack_val idx;
		pop_expect(valtype::i32, ins.src_offset, idx);
		if (ins.a >= ctrl_.size())
		{
			fail_msg("br_table default depth out of range", ins.src_offset);
		}
		ctrl_frame const &def_target{ctrl_[ctrl_.size() - 1 - ins.a]};
		vec<valtype> const &default_types{def_target.is_loop ? def_target.start_types : def_target.end_types};
		for (sz i{}, n{ins.labels.size()}; i != n; ++i)
		{
			u32 const depth{ins.labels[i]};
			if (depth >= ctrl_.size())
			{
				fail_msg("br_table depth out of range", ins.src_offset);
			}
			ctrl_frame const &t{ctrl_[ctrl_.size() - 1 - depth]};
			vec<valtype> const &types{t.is_loop ? t.start_types : t.end_types};
			bool same{types.size() == default_types.size()};
			for (sz j{}, m{types.size()}; same && j != m; ++j)
			{
				if (types[j] != default_types[j])
				{
					same = false;
				}
			}
			if (!same)
			{
				fail_msg("br_table label types do not match", ins.src_offset);
			}
		}
		vec<u32> regs(default_types.size());
		for (sz i{default_types.size()}; i--;)
		{
			stack_val v;
			pop_expect(default_types[i], ins.src_offset, v);
			regs[i] = v.reg;
		}
		if (cur_ != -1)
		{
			str line;
			for (sz i{}, n{ins.labels.size()}; i != n; ++i)
			{
				u32 const depth{ins.labels[i]};
				ctrl_frame const &t{ctrl_[ctrl_.size() - 1 - depth]};
				if (i == 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
					append_reg(line, idx.reg);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " == 0 then\n");
				}
				else
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "elseif ");
					append_reg(line, idx.reg);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " == ", static_cast<u32>(i), " then\n");
				}
				str bl{branch_lines(t, regs)};
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, bl);
			}
			if (ins.labels.size() == 0)
			{
				str bl{branch_lines(def_target, regs)};
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, bl);
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "else\n");
				str bl{branch_lines(def_target, regs)};
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, bl, "end");
			}
			terminate_line(line);
		}
		mark_unreachable();
	}

	void handle_return(instr const &ins) throws
	{
		ctrl_frame const &ff{ctrl_[0]};
		vec<u32> regs(ff.end_types.size());
		for (sz i{ff.end_types.size()}; i--;)
		{
			stack_val v;
			pop_expect(ff.end_types[i], ins.src_offset, v);
			regs[i] = v.reg;
		}
		if (cur_ != -1)
		{
			str line{branch_lines(ff, regs)};
			terminate_line(line);
		}
		mark_unreachable();
	}

	void handle_select(instr const &ins) throws
	{
		stack_val cond;
		pop_expect(valtype::i32, ins.src_offset, cond);
		stack_val b;
		pop_any(ins.src_offset, b);
		stack_val a;
		pop_any(ins.src_offset, a);
		if (!a.unknown && !b.unknown && a.type != b.type)
		{
			fail_msg("select operand type mismatch", ins.src_offset);
		}
		valtype rt{a.unknown ? b.type : a.type};
		if (a.unknown && b.unknown)
		{
			rt = valtype::i32;
		}
		u32 const dst{alloc_reg()};
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
		append_reg(line, cond.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ~= 0 then ");
		append_reg(line, dst);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " else ");
		append_reg(line, dst);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " end");
		emit_line(line);
		push_val(rt, dst);
	}

	void handle_local_get(instr const &ins) throws
	{
		if (ins.a >= locals_.size())
		{
			fail_msg("local index out of range", ins.src_offset);
		}
		u32 const dst{alloc_reg()};
		str line;
		append_reg(line, dst);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		append_reg(line, ins.a);
		emit_line(line);
		push_val(locals_[ins.a], dst);
	}

	void handle_local_set(instr const &ins, bool tee) throws
	{
		if (ins.a >= locals_.size())
		{
			fail_msg("local index out of range", ins.src_offset);
		}
		valtype const t{locals_[ins.a]};
		stack_val v;
		pop_expect(t, ins.src_offset, v);
		str line;
		append_reg(line, ins.a);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		append_reg(line, v.reg);
		emit_line(line);
		if (tee)
		{
			push_val(t, v.reg);
		}
	}

	void handle_global_get(instr const &ins) throws
	{
		if (ins.a >= mod_.globals.size())
		{
			fail_msg("global index out of range", ins.src_offset);
		}
		global_desc const &g{mod_.globals[ins.a]};
		u32 const dst{alloc_reg()};
		str line;
		append_reg(line, dst);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = __G[", ins.a, "]");
		emit_line(line);
		push_val(g.type, dst);
	}

	void handle_global_set(instr const &ins) throws
	{
		if (ins.a >= mod_.globals.size())
		{
			fail_msg("global index out of range", ins.src_offset);
		}
		global_desc const &g{mod_.globals[ins.a]};
		if (!g.mut)
		{
			fail_msg("cannot assign to immutable global", ins.src_offset);
		}
		stack_val v;
		pop_expect(g.type, ins.src_offset, v);
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "__G[", ins.a, "] = ");
		append_reg(line, v.reg);
		emit_line(line);
	}

	void handle_load(instr const &ins) throws
	{
		if (mod_.memories.size() == 0)
		{
			fail_msg("memory instruction without a memory", ins.src_offset);
		}
		stack_val addr;
		pop_expect(valtype::i32, ins.src_offset, addr);
		u32 const ea{alloc_reg()};
		str ea_line;
		append_reg(ea_line, ea);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(ea_line)}, " = W.u32(");
		append_reg(ea_line, addr.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(ea_line)}, ")");
		emit_line(ea_line);
		if (ins.offset != 0)
		{
			str off_line;
			append_reg(off_line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(off_line)}, " = ");
			append_reg(off_line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(off_line)}, " + ", static_cast<u64>(ins.offset));
			emit_line(off_line);
		}
		u32 const dst{alloc_reg()};
		str line;
		switch (ins.op)
		{
		case 0x28: // i32.load
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i32(W.mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
			emit_line(line);
			push_val(valtype::i32, dst);
			break;
		case 0x29: // i64.load
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64(W.mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "), W.mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + 4))");
			emit_line(line);
			push_val(valtype::i64, dst);
			break;
		case 0x2A: // f32.load
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32_from_bits(W.mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
			emit_line(line);
			push_val(valtype::f32, dst);
			break;
		case 0x2B: // f64.load
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f64_from_bits(W.mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "), W.mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + 4))");
			emit_line(line);
			push_val(valtype::f64, dst);
			break;
		case 0x2C: // i32.load8_s
		case 0x2D: // i32.load8_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.mem_read8(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			if (ins.op == 0x2C)
			{
				str l2;
				append_reg(l2, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 128) and (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " - 256) or ");
				append_reg(l2, tmp);
				emit_line(l2);
			}
			else
			{
				str l2;
				append_reg(l2, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = ");
				append_reg(l2, tmp);
				emit_line(l2);
			}
			push_val(valtype::i32, dst);
			break;
		}
		case 0x2E: // i32.load16_s
		case 0x2F: // i32.load16_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.mem_read16(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			if (ins.op == 0x2E)
			{
				str l2;
				append_reg(l2, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 32768) and (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " - 65536) or ");
				append_reg(l2, tmp);
				emit_line(l2);
			}
			else
			{
				str l2;
				append_reg(l2, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = ");
				append_reg(l2, tmp);
				emit_line(l2);
			}
			push_val(valtype::i32, dst);
			break;
		}
		case 0x30: // i64.load8_s
		case 0x31: // i64.load8_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.mem_read8(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, dst);
			if (ins.op == 0x30)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 128 and (W.u32(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ") + 4294967040) or ");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", ");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 128 and 4294967295 or 0)");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", 0)");
			}
			emit_line(l2);
			push_val(valtype::i64, dst);
			break;
		}
		case 0x32: // i64.load16_s
		case 0x33: // i64.load16_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.mem_read16(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, dst);
			if (ins.op == 0x32)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 32768 and (W.u32(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ") + 4294901760) or ");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", ");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 32768 and 4294967295 or 0)");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", 0)");
			}
			emit_line(l2);
			push_val(valtype::i64, dst);
			break;
		}
		case 0x34: // i64.load32_s
		case 0x35: // i64.load32_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.mem_read32(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, dst);
			if (ins.op == 0x34)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 2147483648) and 4294967295 or 0)");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", 0)");
			}
			emit_line(l2);
			push_val(valtype::i64, dst);
			break;
		}
		default:
			fail_msg("internal error: unknown load opcode", ins.src_offset);
		}
	}

	void handle_store(instr const &ins) throws
	{
		if (mod_.memories.size() == 0)
		{
			fail_msg("memory instruction without a memory", ins.src_offset);
		}
		valtype vtype{valtype::i32};
		switch (ins.op)
		{
		case 0x36:
		case 0x3A:
		case 0x3B:
			vtype = valtype::i32;
			break;
		case 0x37:
		case 0x3C:
		case 0x3D:
		case 0x3E:
			vtype = valtype::i64;
			break;
		case 0x38:
			vtype = valtype::f32;
			break;
		case 0x39:
			vtype = valtype::f64;
			break;
		default:
			fail_msg("internal error: unknown store opcode", ins.src_offset);
		}
		stack_val val;
		pop_expect(vtype, ins.src_offset, val);
		stack_val addr;
		pop_expect(valtype::i32, ins.src_offset, addr);
		u32 const ea{alloc_reg()};
		str ea_line;
		append_reg(ea_line, ea);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(ea_line)}, " = W.u32(");
		append_reg(ea_line, addr.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(ea_line)}, ")");
		emit_line(ea_line);
		if (ins.offset != 0)
		{
			str off_line;
			append_reg(off_line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(off_line)}, " = ");
			append_reg(off_line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(off_line)}, " + ", static_cast<u64>(ins.offset));
			emit_line(off_line);
		}
		if (vtype == valtype::i64)
		{
			if (ins.op == 0x37)
			{
				str l1;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, "W.mem_write32(__M, ");
				append_reg(l1, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ", ");
				append_reg(l1, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, "[1])");
				emit_line(l1);
				str l2;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "W.mem_write32(__M, ");
				append_reg(l2, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4, ");
				append_reg(l2, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "[2])");
				emit_line(l2);
			}
			else if (ins.op == 0x3C)
			{
				str l;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write8(__M, ");
				append_reg(l, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "[1])");
				emit_line(l);
			}
			else if (ins.op == 0x3D)
			{
				str l;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write16(__M, ");
				append_reg(l, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "[1])");
				emit_line(l);
			}
			else
			{
				str l;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write32(__M, ");
				append_reg(l, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "[1])");
				emit_line(l);
			}
		}
		else if (vtype == valtype::f32)
		{
			str l;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write32(__M, ");
			append_reg(l, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", W.f32_to_bits(");
			append_reg(l, val.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "))");
			emit_line(l);
		}
		else if (vtype == valtype::f64)
		{
			u32 const lo{alloc_reg()};
			u32 const hi{alloc_reg()};
			str l1;
			append_reg(l1, lo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ", ");
			append_reg(l1, hi);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.f64_to_bits(");
			append_reg(l1, val.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "W.mem_write32(__M, ");
			append_reg(l2, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", ");
			append_reg(l2, lo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ")");
			emit_line(l2);
			str l3;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, "W.mem_write32(__M, ");
			append_reg(l3, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " + 4, ");
			append_reg(l3, hi);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, ")");
			emit_line(l3);
		}
		else
		{
			str l;
			if (ins.op == 0x3A)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write8(__M, ");
			}
			else if (ins.op == 0x3B)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write16(__M, ");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W.mem_write32(__M, ");
			}
			append_reg(l, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
			append_reg(l, val.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ")");
			emit_line(l);
		}
	}

	void handle_bulk_memory(instr const &ins) throws
	{
		sz const off{ins.src_offset};
		if (ins.op == 0xFC09)
		{
			if (ins.a >= mod_.data.size())
			{
				fail_msg("data.drop data index out of range", off);
			}
			if (cur_ != -1)
			{
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "__DATA[", ins.a, "] = nil");
				emit_line(line);
			}
			return;
		}
		if (mod_.memories.size() == 0)
		{
			fail_msg("bulk memory instruction without a memory", off);
		}
		if (ins.op == 0xFC08)
		{
			if (ins.a >= mod_.data.size())
			{
				fail_msg("memory.init data index out of range", off);
			}
			if (ins.b >= mod_.memories.size())
			{
				fail_msg("memory.init memory index out of range", off);
			}
			stack_val n;
			stack_val src;
			stack_val dst;
			pop_expect(valtype::i32, off, n);
			pop_expect(valtype::i32, off, src);
			pop_expect(valtype::i32, off, dst);
			str line;
			if (cur_ != -1)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W.mem_init_range(__M, ");
				append_reg(line, dst.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", __DATA[", ins.a, "], ");
				append_reg(line, src.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				append_reg(line, n.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
			return;
		}
		if (ins.op == 0xFC0A)
		{
			if (ins.a >= mod_.memories.size() || ins.b >= mod_.memories.size())
			{
				fail_msg("memory.copy memory index out of range", off);
			}
			stack_val n;
			stack_val src;
			stack_val dst;
			pop_expect(valtype::i32, off, n);
			pop_expect(valtype::i32, off, src);
			pop_expect(valtype::i32, off, dst);
			if (cur_ != -1)
			{
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W.mem_copy(__M, ");
				append_reg(line, dst.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				append_reg(line, src.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				append_reg(line, n.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
			return;
		}
		// memory.fill
		if (ins.a >= mod_.memories.size())
		{
			fail_msg("memory.fill memory index out of range", off);
		}
		stack_val n;
		stack_val val;
		stack_val dst;
		pop_expect(valtype::i32, off, n);
		pop_expect(valtype::i32, off, val);
		pop_expect(valtype::i32, off, dst);
		if (cur_ != -1)
		{
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W.mem_fill(__M, ");
			append_reg(line, dst.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, val.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, n.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
		}
	}

	void handle_memory_op(instr const &ins) throws
	{
		if (ins.a >= mod_.memories.size())
		{
			fail_msg("memory index out of range", ins.src_offset);
		}
		u32 const dst{alloc_reg()};
		str line;
		append_reg(line, dst);
		if (ins.op == 0x3F)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i32(__M.pages)");
			emit_line(line);
			push_val(valtype::i32, dst);
		}
		else
		{
			stack_val delta;
			pop_expect(valtype::i32, ins.src_offset, delta);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.mem_grow(__M, ");
			append_reg(line, delta.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::i32, dst);
		}
	}

	void handle_call(instr const &ins) throws
	{
		if (ins.a >= mod_.func_type_indices.size())
		{
			fail_msg("call function index out of range", ins.src_offset);
		}
		functype const &ft{mod_.types[mod_.func_type_indices[ins.a]]};
		vec<u32> arg_regs(ft.params.size());
		for (sz i{ft.params.size()}; i--;)
		{
			stack_val v;
			pop_expect(ft.params[i], ins.src_offset, v);
			arg_regs[i] = v.reg;
		}
		vec<u32> res_regs(ft.results.size());
		for (sz i{}, n{res_regs.size()}; i != n; ++i)
		{
			res_regs[i] = alloc_reg();
		}
		str line;
		if (res_regs.size() != 0)
		{
			for (sz i{}, n{res_regs.size()}; i != n; ++i)
			{
				if (i != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				}
				append_reg(line, res_regs[i]);
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "F[", ins.a, "](");
		for (sz i{}, n{arg_regs.size()}; i != n; ++i)
		{
			if (i != 0)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			}
			append_reg(line, arg_regs[i]);
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		for (sz i{}, n{res_regs.size()}; i != n; ++i)
		{
			push_val(ft.results[i], res_regs[i]);
		}
	}

	void handle_call_indirect(instr const &ins) throws
	{
		if (ins.b >= mod_.tables.size())
		{
			fail_msg("call_indirect table index out of range", ins.src_offset);
		}
		if (ins.a >= mod_.types.size())
		{
			fail_msg("call_indirect type index out of range", ins.src_offset);
		}
		functype const &ft{mod_.types[ins.a]};
		stack_val index_val;
		pop_expect(valtype::i32, ins.src_offset, index_val);
		vec<u32> arg_regs(ft.params.size());
		for (sz i{ft.params.size()}; i--;)
		{
			stack_val v;
			pop_expect(ft.params[i], ins.src_offset, v);
			arg_regs[i] = v.reg;
		}
		u32 const idx_reg{alloc_reg()};
		u32 const fi_reg{alloc_reg()};
		str l1;
		append_reg(l1, idx_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.u32(");
		append_reg(l1, index_val.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
		emit_line(l1);
		str l2;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "if ");
		append_reg(l2, idx_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= __T[", ins.b, "].size then W.trap(\"undefined element\") end");
		emit_line(l2);
		str l3;
		append_reg(l3, fi_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = __T[", ins.b, "].cells[");
		append_reg(l3, idx_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, "]");
		emit_line(l3);
		str l4;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l4)}, "if ");
		append_reg(l4, fi_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l4)}, " == nil then W.trap(\"uninitialized element\") end");
		emit_line(l4);
		str l5;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l5)}, "if __FT[");
		append_reg(l5, fi_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l5)}, "] ~= ", canon_[ins.a], " then W.trap(\"indirect call type mismatch\") end");
		emit_line(l5);
		vec<u32> res_regs(ft.results.size());
		for (sz i{}, n{res_regs.size()}; i != n; ++i)
		{
			res_regs[i] = alloc_reg();
		}
		str line;
		if (res_regs.size() != 0)
		{
			for (sz i{}, n{res_regs.size()}; i != n; ++i)
			{
				if (i != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				}
				append_reg(line, res_regs[i]);
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "F[");
		append_reg(line, fi_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "](");
		for (sz i{}, n{arg_regs.size()}; i != n; ++i)
		{
			if (i != 0)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			}
			append_reg(line, arg_regs[i]);
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		for (sz i{}, n{res_regs.size()}; i != n; ++i)
		{
			push_val(ft.results[i], res_regs[i]);
		}
	}

	void gen_binop(valtype in, valtype out, ::fast_io::string_view fn, sz off) throws
	{
		stack_val b;
		pop_expect(in, off, b);
		stack_val a;
		pop_expect(in, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(out, d);
	}

	void gen_binop_wrap_i32(::fast_io::string_view fn, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::i32, off, b);
		stack_val a;
		pop_expect(valtype::i32, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i32(W.", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void gen_unop(valtype in, valtype out, ::fast_io::string_view fn, sz off) throws
	{
		stack_val a;
		pop_expect(in, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(out, d);
	}

	void gen_unop_wrap(valtype in, valtype out, ::fast_io::string_view outer, ::fast_io::string_view fn, sz off) throws
	{
		stack_val a;
		pop_expect(in, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.", outer, "(W.", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
		emit_line(line);
		push_val(out, d);
	}

	void gen_fbin(valtype t, ::fast_io::string_view op, sz off) throws
	{
		stack_val b;
		pop_expect(t, off, b);
		stack_val a;
		pop_expect(t, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		if (t == valtype::f32)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W.f32(");
		}
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ", op, " ");
		append_reg(line, b.reg);
		if (t == valtype::f32)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		}
		emit_line(line);
		push_val(t, d);
	}

	void gen_fcmp(valtype t, ::fast_io::string_view op, sz off) throws
	{
		stack_val b;
		pop_expect(t, off, b);
		stack_val a;
		pop_expect(t, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ", op, " ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") and 1 or 0");
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void gen_icmp(bool is_unsigned, ::fast_io::string_view op, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::i32, off, b);
		stack_val a;
		pop_expect(valtype::i32, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
		if (is_unsigned)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W.u32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") ", op, " W.u32(");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		}
		else
		{
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ", op, " ");
			append_reg(line, b.reg);
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") and 1 or 0");
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void gen_i64cmp(::fast_io::string_view fn, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::i64, off, b);
		stack_val a;
		pop_expect(valtype::i64, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void gen_const_i32(i32 value, sz off) throws
	{
		(void)off;
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ", value);
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void handle_numeric(instr const &ins) throws
	{
		sz const off{ins.src_offset};
		switch (ins.op)
		{
		case 0x45: // i32.eqz
		{
			stack_val a;
			pop_expect(valtype::i32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " == 0) and 1 or 0");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0x46:
			gen_icmp(false, "==", off);
			return;
		case 0x47:
			gen_icmp(false, "~=", off);
			return;
		case 0x48:
			gen_icmp(false, "<", off);
			return;
		case 0x49:
			gen_icmp(true, "<", off);
			return;
		case 0x4A:
			gen_icmp(false, ">", off);
			return;
		case 0x4B:
			gen_icmp(true, ">", off);
			return;
		case 0x4C:
			gen_icmp(false, "<=", off);
			return;
		case 0x4D:
			gen_icmp(true, "<=", off);
			return;
		case 0x4E:
			gen_icmp(false, ">=", off);
			return;
		case 0x4F:
			gen_icmp(true, ">=", off);
			return;
		case 0x50: // i64.eqz
		{
			stack_val a;
			pop_expect(valtype::i64, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "[1] == 0 and ");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "[2] == 0) and 1 or 0");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0x51:
			gen_i64cmp("i64_eq", off);
			return;
		case 0x52:
			gen_i64cmp("i64_ne", off);
			return;
		case 0x53:
			gen_i64cmp("i64_lt_s", off);
			return;
		case 0x54:
			gen_i64cmp("i64_lt_u", off);
			return;
		case 0x55:
			gen_i64cmp("i64_gt_s", off);
			return;
		case 0x56:
			gen_i64cmp("i64_gt_u", off);
			return;
		case 0x57:
			gen_i64cmp("i64_le_s", off);
			return;
		case 0x58:
			gen_i64cmp("i64_le_u", off);
			return;
		case 0x59:
			gen_i64cmp("i64_ge_s", off);
			return;
		case 0x5A:
			gen_i64cmp("i64_ge_u", off);
			return;
		case 0x5B:
			gen_fcmp(valtype::f32, "==", off);
			return;
		case 0x5C:
			gen_fcmp(valtype::f32, "~=", off);
			return;
		case 0x5D:
			gen_fcmp(valtype::f32, "<", off);
			return;
		case 0x5E:
			gen_fcmp(valtype::f32, ">", off);
			return;
		case 0x5F:
			gen_fcmp(valtype::f32, "<=", off);
			return;
		case 0x60:
			gen_fcmp(valtype::f32, ">=", off);
			return;
		case 0x61:
			gen_fcmp(valtype::f64, "==", off);
			return;
		case 0x62:
			gen_fcmp(valtype::f64, "~=", off);
			return;
		case 0x63:
			gen_fcmp(valtype::f64, "<", off);
			return;
		case 0x64:
			gen_fcmp(valtype::f64, ">", off);
			return;
		case 0x65:
			gen_fcmp(valtype::f64, "<=", off);
			return;
		case 0x66:
			gen_fcmp(valtype::f64, ">=", off);
			return;
		case 0x67:
			gen_unop(valtype::i32, valtype::i32, "clz32", off);
			return;
		case 0x68:
			gen_unop(valtype::i32, valtype::i32, "ctz32", off);
			return;
		case 0x69:
			gen_unop(valtype::i32, valtype::i32, "popcnt32", off);
			return;
		case 0x6A:
			gen_binop(valtype::i32, valtype::i32, "iadd", off);
			return;
		case 0x6B:
			gen_binop(valtype::i32, valtype::i32, "isub", off);
			return;
		case 0x6C:
			gen_binop(valtype::i32, valtype::i32, "imul", off);
			return;
		case 0x6D:
			gen_binop(valtype::i32, valtype::i32, "idiv_s", off);
			return;
		case 0x6E:
			gen_binop(valtype::i32, valtype::i32, "idiv_u", off);
			return;
		case 0x6F:
			gen_binop(valtype::i32, valtype::i32, "irem_s", off);
			return;
		case 0x70:
			gen_binop(valtype::i32, valtype::i32, "irem_u", off);
			return;
		case 0x71:
			gen_binop_wrap_i32("band", off);
			return;
		case 0x72:
			gen_binop_wrap_i32("bor", off);
			return;
		case 0x73:
			gen_binop_wrap_i32("bxor", off);
			return;
		case 0x74:
			gen_binop_wrap_i32("shl", off);
			return;
		case 0x75:
			gen_binop_wrap_i32("shr_s", off);
			return;
		case 0x76:
			gen_binop_wrap_i32("shr_u", off);
			return;
		case 0x77:
			gen_binop_wrap_i32("rotl", off);
			return;
		case 0x78:
			gen_binop_wrap_i32("rotr", off);
			return;
		case 0x79:
			gen_unop(valtype::i64, valtype::i64, "i64_clz", off);
			return;
		case 0x7A:
			gen_unop(valtype::i64, valtype::i64, "i64_ctz", off);
			return;
		case 0x7B:
			gen_unop(valtype::i64, valtype::i64, "i64_popcnt", off);
			return;
		case 0x7C:
			gen_binop(valtype::i64, valtype::i64, "i64_add", off);
			return;
		case 0x7D:
			gen_binop(valtype::i64, valtype::i64, "i64_sub", off);
			return;
		case 0x7E:
			gen_binop(valtype::i64, valtype::i64, "i64_mul", off);
			return;
		case 0x7F:
			gen_binop(valtype::i64, valtype::i64, "i64_div_s", off);
			return;
		case 0x80:
			gen_binop(valtype::i64, valtype::i64, "i64_div_u", off);
			return;
		case 0x81:
			gen_binop(valtype::i64, valtype::i64, "i64_rem_s", off);
			return;
		case 0x82:
			gen_binop(valtype::i64, valtype::i64, "i64_rem_u", off);
			return;
		case 0x83:
			gen_binop(valtype::i64, valtype::i64, "i64_band", off);
			return;
		case 0x84:
			gen_binop(valtype::i64, valtype::i64, "i64_bor", off);
			return;
		case 0x85:
			gen_binop(valtype::i64, valtype::i64, "i64_bxor", off);
			return;
		case 0x86:
			gen_binop(valtype::i64, valtype::i64, "i64_shl", off);
			return;
		case 0x87:
			gen_binop(valtype::i64, valtype::i64, "i64_shr_s", off);
			return;
		case 0x88:
			gen_binop(valtype::i64, valtype::i64, "i64_shr_u", off);
			return;
		case 0x89:
			gen_binop(valtype::i64, valtype::i64, "i64_rotl", off);
			return;
		case 0x8A:
			gen_binop(valtype::i64, valtype::i64, "i64_rotr", off);
			return;
		case 0x8B:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "fabs", off);
			return;
		case 0x8C:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "fneg", off);
			return;
		case 0x8D:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "fceil", off);
			return;
		case 0x8E:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "ffloor", off);
			return;
		case 0x8F:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "ftrunc", off);
			return;
		case 0x90:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "fnearest", off);
			return;
		case 0x91:
			gen_unop_wrap(valtype::f32, valtype::f32, "f32", "fsqrt", off);
			return;
		case 0x92:
			gen_fbin(valtype::f32, "+", off);
			return;
		case 0x93:
			gen_fbin(valtype::f32, "-", off);
			return;
		case 0x94:
			gen_fbin(valtype::f32, "*", off);
			return;
		case 0x95:
			gen_fbin(valtype::f32, "/", off);
			return;
		case 0x96:
			gen_binop(valtype::f32, valtype::f32, "fmin", off);
			return;
		case 0x97:
			gen_binop(valtype::f32, valtype::f32, "fmax", off);
			return;
		case 0x98:
			gen_binop(valtype::f32, valtype::f32, "fcopysign32", off);
			return;
		case 0x99:
			gen_unop(valtype::f64, valtype::f64, "fabs", off);
			return;
		case 0x9A:
			gen_unop(valtype::f64, valtype::f64, "fneg", off);
			return;
		case 0x9B:
			gen_unop(valtype::f64, valtype::f64, "fceil", off);
			return;
		case 0x9C:
			gen_unop(valtype::f64, valtype::f64, "ffloor", off);
			return;
		case 0x9D:
			gen_unop(valtype::f64, valtype::f64, "ftrunc", off);
			return;
		case 0x9E:
			gen_unop(valtype::f64, valtype::f64, "fnearest", off);
			return;
		case 0x9F:
			gen_unop(valtype::f64, valtype::f64, "fsqrt", off);
			return;
		case 0xA0:
			gen_fbin(valtype::f64, "+", off);
			return;
		case 0xA1:
			gen_fbin(valtype::f64, "-", off);
			return;
		case 0xA2:
			gen_fbin(valtype::f64, "*", off);
			return;
		case 0xA3:
			gen_fbin(valtype::f64, "/", off);
			return;
		case 0xA4:
			gen_binop(valtype::f64, valtype::f64, "fmin", off);
			return;
		case 0xA5:
			gen_binop(valtype::f64, valtype::f64, "fmax", off);
			return;
		case 0xA6:
			gen_binop(valtype::f64, valtype::f64, "fcopysign64", off);
			return;
		case 0xA7: // i32.wrap_i64
		{
			stack_val a;
			pop_expect(valtype::i64, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "[1])");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xA8:
		case 0xAA:
		{
			valtype const t{ins.op == 0xA8 ? valtype::f32 : valtype::f64};
			gen_unop(t, valtype::i32, "trunc_i32_s", off);
			return;
		}
		case 0xA9:
		case 0xAB:
		{
			valtype const t{ins.op == 0xA9 ? valtype::f32 : valtype::f64};
			gen_unop(t, valtype::i32, "trunc_i32_u", off);
			return;
		}
		case 0xAC:
			gen_unop(valtype::i32, valtype::i64, "i64_extend_s", off);
			return;
		case 0xAD:
			gen_unop(valtype::i32, valtype::i64, "i64_extend_u", off);
			return;
		case 0xAE:
		case 0xB0:
		{
			valtype const t{ins.op == 0xAE ? valtype::f32 : valtype::f64};
			gen_unop(t, valtype::i64, "trunc_i64_s", off);
			return;
		}
		case 0xAF:
		case 0xB1:
		{
			valtype const t{ins.op == 0xAF ? valtype::f32 : valtype::f64};
			gen_unop(t, valtype::i64, "trunc_i64_u", off);
			return;
		}
		case 0xB2: // f32.convert_i32_s
		{
			stack_val a;
			pop_expect(valtype::i32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::f32, d);
			return;
		}
		case 0xB3: // f32.convert_i32_u
		{
			stack_val a;
			pop_expect(valtype::i32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32(W.u32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
			emit_line(line);
			push_val(valtype::f32, d);
			return;
		}
		case 0xB4:
		case 0xB5:
		{
			stack_val a;
			pop_expect(valtype::i64, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			if (ins.op == 0xB4)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32(W.i64_to_f64_s(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32(W.i64_to_f64_u(");
			}
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
			emit_line(line);
			push_val(valtype::f32, d);
			return;
		}
		case 0xB6:
			gen_unop(valtype::f64, valtype::f32, "f32", off);
			return;
		case 0xB7: // f64.convert_i32_s
		{
			stack_val a;
			pop_expect(valtype::i32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, a.reg);
			emit_line(line);
			push_val(valtype::f64, d);
			return;
		}
		case 0xB8: // f64.convert_i32_u
		{
			stack_val a;
			pop_expect(valtype::i32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.u32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::f64, d);
			return;
		}
		case 0xB9:
		case 0xBA:
		{
			stack_val a;
			pop_expect(valtype::i64, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			if (ins.op == 0xB9)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64_to_f64_s(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64_to_f64_u(");
			}
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::f64, d);
			return;
		}
		case 0xBB: // f64.promote_f32
		{
			stack_val a;
			pop_expect(valtype::f32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, a.reg);
			emit_line(line);
			push_val(valtype::f64, d);
			return;
		}
		case 0xBC: // i32.reinterpret_f32
		{
			stack_val a;
			pop_expect(valtype::f32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i32(W.f32_to_bits(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xBD: // i64.reinterpret_f64
		{
			stack_val a;
			pop_expect(valtype::f64, off, a);
			u32 const lo{alloc_reg()};
			u32 const hi{alloc_reg()};
			u32 const d{alloc_reg()};
			str l1;
			append_reg(l1, lo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ", ");
			append_reg(l1, hi);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W.f64_to_bits(");
			append_reg(l1, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W.i64(");
			append_reg(l2, lo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", ");
			append_reg(l2, hi);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ")");
			emit_line(l2);
			push_val(valtype::i64, d);
			return;
		}
		case 0xBE: // f32.reinterpret_i32
		{
			stack_val a;
			pop_expect(valtype::i32, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f32_from_bits(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::f32, d);
			return;
		}
		case 0xBF: // f64.reinterpret_i64
		{
			stack_val a;
			pop_expect(valtype::i64, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.f64_from_bits(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "[1], ");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "[2])");
			emit_line(line);
			push_val(valtype::f64, d);
			return;
		}
		case 0xC0:
			gen_unop(valtype::i32, valtype::i32, "i32_extend8_s", off);
			return;
		case 0xC1:
			gen_unop(valtype::i32, valtype::i32, "i32_extend16_s", off);
			return;
		case 0xC2:
			gen_unop(valtype::i64, valtype::i64, "i64_extend8_s", off);
			return;
		case 0xC3:
			gen_unop(valtype::i64, valtype::i64, "i64_extend16_s", off);
			return;
		case 0xC4:
			gen_unop(valtype::i64, valtype::i64, "i64_extend32_s", off);
			return;
		case 0xFC00:
			gen_unop(valtype::f32, valtype::i32, "trunc_sat_i32_s", off);
			return;
		case 0xFC01:
			gen_unop(valtype::f32, valtype::i32, "trunc_sat_i32_u", off);
			return;
		case 0xFC02:
			gen_unop(valtype::f64, valtype::i32, "trunc_sat_i32_s", off);
			return;
		case 0xFC03:
			gen_unop(valtype::f64, valtype::i32, "trunc_sat_i32_u", off);
			return;
		case 0xFC04:
			gen_unop(valtype::f32, valtype::i64, "trunc_sat_i64_s", off);
			return;
		case 0xFC05:
			gen_unop(valtype::f32, valtype::i64, "trunc_sat_i64_u", off);
			return;
		case 0xFC06:
			gen_unop(valtype::f64, valtype::i64, "trunc_sat_i64_s", off);
			return;
		case 0xFC07:
			gen_unop(valtype::f64, valtype::i64, "trunc_sat_i64_u", off);
			return;
		case 0xFC08: // memory.init
		case 0xFC09: // data.drop
		case 0xFC0A: // memory.copy
		case 0xFC0B: // memory.fill
			handle_bulk_memory(ins);
			return;
		case 0xFC13: // i64.add128
		case 0xFC14: // i64.sub128
		{
			stack_val bhi;
			stack_val blo;
			stack_val ahi;
			stack_val alo;
			pop_expect(valtype::i64, off, bhi);
			pop_expect(valtype::i64, off, blo);
			pop_expect(valtype::i64, off, ahi);
			pop_expect(valtype::i64, off, alo);
			u32 const dlo{alloc_reg()};
			u32 const dhi{alloc_reg()};
			str line;
			append_reg(line, dlo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, dhi);
			if (ins.op == 0xFC13)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64_add128(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64_sub128(");
			}
			append_reg(line, alo.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, ahi.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, blo.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, bhi.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::i64, dlo);
			push_val(valtype::i64, dhi);
			return;
		}
		case 0xFC15: // i64.mul_wide_s
		case 0xFC16: // i64.mul_wide_u
		{
			stack_val b;
			stack_val a;
			pop_expect(valtype::i64, off, b);
			pop_expect(valtype::i64, off, a);
			u32 const dlo{alloc_reg()};
			u32 const dhi{alloc_reg()};
			str line;
			append_reg(line, dlo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, dhi);
			if (ins.op == 0xFC15)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64_mul_wide_s(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W.i64_mul_wide_u(");
			}
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::i64, dlo);
			push_val(valtype::i64, dhi);
			return;
		}
		default:
			fail(::fast_io::concat_fast_io("unsupported instruction opcode 0x", static_cast<u32>(ins.op)), off);
		}
	}

	wasm_module const &mod_;
	u32 func_index_;
	sz file_size_;
	vec<u32> const &canon_;
	func_body const *body_{};
	functype ft_{};
	vec<valtype> locals_;
	vec<lua_block> blocks_;
	vec<ctrl_frame> ctrl_;
	vec<stack_val> stack_;
	i32 cur_{};
	u32 next_vreg_{};
};

void append_bytes_literal(str &out, vec<u8> const &bytes, sz offset, sz size)
{
	static constexpr ::fast_io::cstring_view digits{"0123456789"};
	::fast_io::ostring_ref_fast_io writer{__builtin_addressof(out)};
	::fast_io::io::print(writer, "\"");
	for (sz i{}; i != size; ++i)
	{
		u8 const b{bytes[offset + i]};
		::fast_io::io::print(writer, ::fast_io::mnp::chvw('\\'),
							 ::fast_io::mnp::chvw(digits[(b / 100) % 10]),
							 ::fast_io::mnp::chvw(digits[(b / 10) % 10]), ::fast_io::mnp::chvw(digits[b % 10]));
	}
	::fast_io::io::print(writer, "\"");
}

void append_string_literal(str &out, vec<u8> const &bytes)
{
	append_bytes_literal(out, bytes, 0, bytes.size());
}

void append_u64_bits_expr(str &out, u64 bits)
{
	u32 const lo{static_cast<u32>(bits & 0xFFFFFFFFull)};
	u32 const hi{static_cast<u32>((bits >> 32) & 0xFFFFFFFFull)};
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "W.i64(", lo, ", ", hi, ")");
}

void emit_const_expr(str &out, wasm_module const &mod, const_expr const &e)
{
	(void)mod;
	if (e.is_global_get)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "__G[", e.global_index, "]");
		return;
	}
	switch (e.type)
	{
	case valtype::i32:
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, static_cast<i32>(static_cast<u32>(e.bits)));
		break;
	case valtype::i64:
		append_u64_bits_expr(out, e.bits);
		break;
	case valtype::f32:
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "W.f32_from_bits(", static_cast<u32>(e.bits), ")");
		break;
	case valtype::f64:
	{
		u32 const lo{static_cast<u32>(e.bits & 0xFFFFFFFFull)};
		u32 const hi{static_cast<u32>((e.bits >> 32) & 0xFFFFFFFFull)};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "W.f64_from_bits(", lo, ", ", hi, ")");
		break;
	}
	}
}

u32 canonical_type(wasm_module const &mod, vec<u32> const &canon, u32 type_index)
{
	(void)mod;
	return canon[type_index];
}

} // namespace

str emit_lua(wasm_module const &mod, str const &filename, emit_options const &opts) throws
{
	(void)filename;
	(void)opts;
	// Canonicalize structurally equal function types so call_indirect matches by type.
	vec<u32> canon(mod.types.size());
	for (sz i{}, n{mod.types.size()}; i != n; ++i)
	{
		canon[i] = static_cast<u32>(i);
		for (sz j{}; j != i; ++j)
		{
			functype const &a{mod.types[i]};
			functype const &b{mod.types[j]};
			bool same{a.params.size() == b.params.size() && a.results.size() == b.results.size()};
			for (sz k{}, param_count{a.params.size()}; same && k != param_count; ++k)
			{
				same = a.params[k] == b.params[k];
			}
			for (sz k{}, result_count{a.results.size()}; same && k != result_count; ++k)
			{
				same = a.results[k] == b.results[k];
			}
			if (same)
			{
				canon[i] = canon[j];
				break;
			}
		}
	}

	// Lower all functions first.
	u32 const imported{mod.imported_func_count};
	u32 const total_funcs{static_cast<u32>(mod.func_type_indices.size())};
	vec<str> lowered_funcs(total_funcs);
	for (u32 fi{imported}, n{total_funcs}; fi != n; ++fi)
	{
		function_lowerer lower{mod, fi, 0, canon};
		lower.run();
		lowered_funcs[fi] = lower.render();
	}

	bool has_data_ops{};
	for (sz fi{}, n{mod.bodies.size()}; fi != n && !has_data_ops; ++fi)
	{
		for (sz ii{}, m{mod.bodies[fi].code.size()}; ii != m; ++ii)
		{
			u16 const op{mod.bodies[fi].code[ii].op};
			if (op == 0xFC08 || op == 0xFC09)
			{
				has_data_ops = true;
				break;
			}
		}
	}
	str out;
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "-- generated by wowcc-wasm2lua (target vanillalua-wow)\n", "local __w2l = (function()\n", ::fast_io::string_view{wow_lua_runtime}, "end)()\n\n", "local function __w2l_instantiate(__imports)\n", "\t__imports = __imports or {}\n", "\tlocal W = __w2l\n", "\tlocal F = {}\n", "\tlocal __G = {}\n", "\tlocal __T = {}\n", "\tlocal __M = nil\n", "\tlocal E = {}\n", "\tlocal __FT = {}\n");
	if (has_data_ops)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tlocal __DATA = {}\n");
		for (sz i{}, n{mod.data.size()}; i != n; ++i)
		{
			data_segment const &seg{mod.data[i]};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t__DATA[", static_cast<u32>(i), "] = ");
			append_bytes_literal(out, seg.bytes, 0, seg.bytes.size());
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
		}
	}
	// Function type map (canonical ids).
	for (u32 fi{}, n{total_funcs}; fi != n; ++fi)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t__FT[", fi, "] = ", canonical_type(mod, canon, mod.func_type_indices[fi]), "\n");
	}
	// Resolve imports.
	u32 imp_func_i{};
	u32 imp_table_i{};
	u32 imp_glob_i{};
	for (sz i{}, n{mod.imports.size()}; i != n; ++i)
	{
		import_entry const &e{mod.imports[i]};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tdo\n\t\tlocal __imp = __imports[");
		append_string_literal(out, e.module_name);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "]\n\t\tif __imp == nil then error(\"missing import module\", 0) end\n\t\t__imp = __imp[");
		append_string_literal(out, e.field_name);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "]\n");
		switch (e.kind)
		{
		case import_kind::func:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tif type(__imp) ~= \"function\" then error(\"imported function is not callable\", 0) end\n\t\tF[", imp_func_i, "] = __imp\n");
			++imp_func_i;
			break;
		case import_kind::memory:
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tif type(__imp) ~= \"table\" then error(\"imported memory is not an object\", 0) end\n\t\t__M = __imp\n");
			break;
		}
		case import_kind::table:
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tif type(__imp) ~= \"table\" then error(\"imported table is not an object\", 0) end\n\t\t__T[", imp_table_i, "] = __imp\n");
			++imp_table_i;
			break;
		}
		case import_kind::global:
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tif type(__imp) == \"table\" then __imp = __imp.value end\n\t\t__G[", imp_glob_i, "] = __imp\n");
			++imp_glob_i;
			break;
		}
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tend\n");
	}
	// Allocate defined memories and tables.
	{
		for (sz i{}, n{mod.memories.size()}; i != n; ++i)
		{
			memory_desc const &m{mod.memories[i]};
			if (m.imported)
			{
				continue;
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t__M = W.new_memory(", m.lim.min, ", ", m.lim.has_max ? m.lim.max : 65536u, ")\n");
		}
	}
	{
		for (sz i{}, n{mod.tables.size()}; i != n; ++i)
		{
			table_desc const &t{mod.tables[i]};
			if (t.imported)
			{
				continue;
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t__T[", i, "] = W.new_table(", t.lim.min, ", ", t.lim.has_max ? t.lim.max : t.lim.min, ")\n");
		}
	}
	// Initialize globals in index order.
	for (sz i{}, n{mod.globals.size()}; i != n; ++i)
	{
		global_desc const &g{mod.globals[i]};
		if (g.imported)
		{
			continue;
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t__G[", i, "] = ");
		emit_const_expr(out, mod, g.init);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
	}
	// Define functions.
	for (u32 fi{imported}, n{total_funcs}; fi != n; ++fi)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, lowered_funcs[fi]);
	}
	// Initialize element segments.
	for (sz i{}, n{mod.elems.size()}; i != n; ++i)
	{
		elem_segment const &seg{mod.elems[i]};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tdo\n\t\tlocal __off = W.u32(");
		emit_const_expr(out, mod, seg.offset);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ")\n\t\tlocal __tab = __T[", seg.table_index, "]\n\t\tif __off + ", static_cast<u32>(seg.func_indices.size()), " > __tab.size then W.trap(\"out of bounds table access\") end\n");
		for (sz j{}, m{seg.func_indices.size()}; j != m; ++j)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t__tab.cells[__off + ", static_cast<u32>(j), "] = ", seg.func_indices[j], "\n");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tend\n");
	}
	// Initialize data segments.
	for (sz i{}, n{mod.data.size()}; i != n; ++i)
	{
		data_segment const &seg{mod.data[i]};
		if (seg.passive)
		{
			continue;
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tdo\n\t\tlocal __off = W.u32(");
		emit_const_expr(out, mod, seg.offset);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ")\n");
		sz const chunk{2048};
		sz const total{seg.bytes.size()};
		sz const chunk_count{(total + chunk - 1) / chunk};
		for (sz ci{}; ci != chunk_count; ++ci)
		{
			sz const p{ci * chunk};
			sz const len{(total - p < chunk) ? (total - p) : chunk};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tW.mem_init(__M, __off + ", static_cast<u32>(p), ", ");
			append_bytes_literal(out, seg.bytes, p, len);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ")\n");
		}
		if (has_data_ops)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t__DATA[", static_cast<u32>(i), "] = nil\n");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tend\n");
	}
	// Exports.
	for (sz i{}, n{mod.exports.size()}; i != n; ++i)
	{
		export_entry const &e{mod.exports[i]};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tE[");
		append_string_literal(out, e.name);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "] = ");
		switch (e.kind)
		{
		case export_kind::func:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "F[", e.index, "]");
			break;
		case export_kind::memory:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "__M");
			break;
		case export_kind::table:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "__T[", e.index, "]");
			break;
		case export_kind::global:
		{
			global_desc const &g{mod.globals[e.index]};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "setmetatable({}, { __index = function() return __G[", e.index, "] end, __newindex = function(_, v) ");
			if (g.mut)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "__G[", e.index, "] = v");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "error(\"immutable global\", 0)");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " end })");
			break;
		}
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
	}
	// Start function.
	if (mod.has_start)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tF[", mod.start_index, "]()\n");
	}
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\treturn { exports = E }\n", "end\n\n", "return { instantiate = __w2l_instantiate, new_memory = __w2l.new_memory, new_table = __w2l.new_table }\n");
	return out;
}

} // namespace wowcc::wasm2lua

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
	bool is_i32_const{};
	u32 i32_const{};
	bool pinned{};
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
	function_lowerer(wasm_module const &mod, u32 func_index, sz file_size, vec<u32> const &canon,
					 vec<u32> const &global_bases, bool memtag, bool no_bounds_check) throws
		: mod_(mod),
		  func_index_(func_index),
		  file_size_(file_size),
		  canon_(canon),
		  global_bases_(global_bases),
		  memtag_(memtag),
		  no_bounds_check_(no_bounds_check)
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
		param_regs_ = 0;
		for (valtype const t : ft_.params)
		{
			param_regs_ += value_reg_count(t);
		}
		if (param_regs_ > REG_LOCAL_LIMIT)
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
		local_bases_.resize(locals_.size());
		u32 param_slot{};
		for (sz i{}, n{ft_.params.size()}; i != n; ++i)
		{
			local_bases_[i] = param_slot;
			param_slot += value_reg_count(ft_.params[i]);
		}
		next_vreg_ = param_slot;
		ensure_reg_flags();

		ctrl_frame ff{};
		ff.is_function = true;
		ff.emit_active = true;
		ff.end_types = ft_.results;
		ff.height = 0;
		ctrl_.push_back(ff);

		for (sz i{ft_.params.size()}, n{locals_.size()}; i != n; ++i)
		{
			valtype const t{locals_[i]};
			u32 const count{value_reg_count(t)};
			u32 const dst{alloc_regs(count)};
			local_bases_[i] = dst;
			for (u32 k{}; k != count; ++k)
			{
				str line;
				append_reg(line, dst + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = 0");
				emit_line(line);
			}
		}
		direct_local_alias_.resize(locals_.size());
		{
			vec<sz> first_get(locals_.size(), static_cast<sz>(-1));
			vec<sz> last_set(locals_.size(), static_cast<sz>(-1));
			for (sz ip{}, n{body_->code.size()}; ip != n; ++ip)
			{
				instr const &ins{body_->code[ip]};
				if (ins.op == 0x20 && ins.a < locals_.size())
				{
					if (first_get[ins.a] == static_cast<sz>(-1))
					{
						first_get[ins.a] = ip;
					}
				}
				else if ((ins.op == 0x21 || ins.op == 0x22) && ins.a < locals_.size())
				{
					last_set[ins.a] = ip;
				}
			}
			for (sz i{}, n{locals_.size()}; i != n; ++i)
			{
				direct_local_alias_[i] = (last_set[i] == static_cast<sz>(-1) ||
										  (first_get[i] != static_cast<sz>(-1) && last_set[i] < first_get[i]))
											 ? 1
											 : 0;
			}
		}
		scratch_allocs_.clear();
	}

	void release_unused_scratch()
	{
		ensure_reg_flags();
		if (scratch_allocs_.is_empty())
		{
			return;
		}
		vec<u8> live;
		live.resize(next_vreg_);
		for (stack_val const &sv : stack_)
		{
			if (sv.unknown)
			{
				continue;
			}
			u32 const cnt{value_reg_count(sv.type)};
			for (u32 k{}; k != cnt; ++k)
			{
				u32 const r{sv.reg + k};
				if (r < next_vreg_)
				{
					live[r] = 1;
				}
			}
		}
		for (ctrl_frame const &f : ctrl_)
		{
			for (sz i{}, n{f.param_regs.size()}; i != n; ++i)
			{
				u32 const cnt{value_reg_count(f.start_types[i])};
				for (u32 k{}; k != cnt; ++k)
				{
					u32 const r{f.param_regs[i] + k};
					if (r < next_vreg_)
					{
						live[r] = 1;
					}
				}
			}
			for (sz i{}, n{f.result_regs.size()}; i != n; ++i)
			{
				u32 const cnt{value_reg_count(f.end_types[i])};
				for (u32 k{}; k != cnt; ++k)
				{
					u32 const r{f.result_regs[i] + k};
					if (r < next_vreg_)
					{
						live[r] = 1;
					}
				}
			}
		}
		for (reg_alloc const &a : scratch_allocs_)
		{
			bool any{};
			for (u32 k{}; k != a.count; ++k)
			{
				if (a.base + k < next_vreg_ && live[a.base + k] != 0)
				{
					any = true;
					break;
				}
			}
			if (!any)
			{
				release_regs(a.base, a.count);
			}
		}
		scratch_allocs_.clear();
	}

	void handle_i32_mul_add_const(u32 add_const, sz off) throws
	{
		stack_val c;
		pop_expect(valtype::i32, off, c);
		stack_val a;
		pop_expect(valtype::i32, off, a);
		i32 const mul_const{static_cast<i32>(c.i32_const >= 2147483648u ? c.i32_const - 4294967296u : c.i32_const)};
		i32 const add_signed{static_cast<i32>(add_const >= 2147483648u ? add_const - 4294967296u : add_const)};
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * ", mul_const, " + ", add_signed, ") % 4294967296");
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void run() throws
	{
		for (sz ip{}, n{body_->code.size()}; ip != n; ++ip)
		{
			commit_pending();
			instr const &ins{body_->code[ip]};
			if (ctrl_.size() == 0)
			{
				fail_msg("instruction after function end", ins.src_offset);
			}
			if (ins.op == 0x6C && ip + 2 < n && body_->code[ip + 1].op == 0x41 && body_->code[ip + 2].op == 0x6A &&
				stack_.size() >= 2 && stack_.back().is_i32_const &&
				(stack_.back().i32_const <= 2097152u || stack_.back().i32_const >= 4294967296u - 2097152u))
			{
				u32 const add_const{static_cast<u32>(body_->code[ip + 1].imm)};
				if (add_const <= 2097152u || add_const >= 4294967296u - 2097152u)
				{
					handle_i32_mul_add_const(add_const, ins.src_offset);
					release_unused_scratch();
					ip += 2;
					continue;
				}
			}
			handle_instruction(ins);
			release_unused_scratch();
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
		return param_regs_;
	}

	str render() throws
	{
		str out;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tF[", func_index_, "] = function(");
		for (u32 i{}, n{param_regs_}; i != n; ++i)
		{
			if (i != 0)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ", ");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "v", i);
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ")\n");
		u32 const limit{next_vreg_ < REG_LOCAL_LIMIT ? next_vreg_ : REG_LOCAL_LIMIT};
		if (limit > param_regs_)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tlocal ");
			bool first{true};
			for (u32 i{param_regs_}, n{limit}; i != n; ++i)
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
		bool simple_single{blocks_.size() == 1};
		if (simple_single)
		{
			::fast_io::string_view const code{blocks_[0].code.subview(0)};
			for (sz pos{}, cn{code.size()}; pos + 2 < cn; ++pos)
			{
				if (code[pos] == 'p' && code[pos + 1] == 'c' && code[pos + 2] == ' ')
				{
					simple_single = false;
					break;
				}
			}
		}
		if (simple_single)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, blocks_[0].code);
			if (!blocks_[0].terminated)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\t\terror(\"invalid state\", 0)\n");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\tend\n");
			return out;
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tlocal pc = 0\n", "\t\twhile true do\n");
		emit_dispatch(out, 0, blocks_.size());
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\t\tend\n\tend\n");
		return out;
	}

private:
	void emit_dispatch(str &out, sz lo, sz hi) throws
	{
		if (hi - lo <= 4)
		{
			for (sz bi{lo}; bi != hi; ++bi)
			{
				if (bi == lo)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "if pc == ", static_cast<u32>(bi), " then\n");
				}
				else
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "elseif pc == ", static_cast<u32>(bi), " then\n");
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, blocks_[bi].code);
				if (!blocks_[bi].terminated)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "error(\"invalid state\", 0)\n");
				}
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "else\nerror(\"invalid state\", 0)\nend\n");
			return;
		}
		sz const mid{lo + (hi - lo) / 2};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "if pc < ", static_cast<u32>(mid), " then\n");
		emit_dispatch(out, lo, mid);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "else\n");
		emit_dispatch(out, mid, hi);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "end\n");
	}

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

	static u32 value_reg_count(valtype t) noexcept
	{
		if (t == valtype::i64)
		{
			return 2u;
		}
		if (t == valtype::v128)
		{
			return 4u;
		}
		return 1u;
	}

	void ensure_reg_flags()
	{
		if (free_regs_.size() < next_vreg_)
		{
			free_regs_.resize(next_vreg_);
		}
		if (pending_free_.size() < next_vreg_)
		{
			pending_free_.resize(next_vreg_);
		}
	}

	u32 alloc_regs(u32 count)
	{
		ensure_reg_flags();
		for (u32 start{}; start < next_vreg_; ++start)
		{
			if (free_regs_[start] == 0)
			{
				continue;
			}
			bool ok{true};
			for (u32 k{1}; k < count; ++k)
			{
				if (start + k >= next_vreg_ || free_regs_[start + k] == 0)
				{
					ok = false;
					break;
				}
			}
			if (!ok)
			{
				continue;
			}
			for (u32 k{}; k < count; ++k)
			{
				free_regs_[start + k] = 0;
			}
			scratch_allocs_.push_back(reg_alloc{start, count});
			return start;
		}
		u32 const base{next_vreg_};
		next_vreg_ += count;
		ensure_reg_flags();
		for (u32 k{}; k < count; ++k)
		{
			free_regs_[base + k] = 0;
			pending_free_[base + k] = 0;
		}
		scratch_allocs_.push_back(reg_alloc{base, count});
		return base;
	}

	u32 alloc_reg()
	{
		return alloc_regs(1);
	}

	void schedule_free(u32 base, u32 count)
	{
		ensure_reg_flags();
		for (u32 k{}; k < count; ++k)
		{
			u32 const r{base + k};
			if (r < pending_free_.size() && pending_free_[r] == 0)
			{
				pending_free_[r] = 1;
				pending_list_.push_back(r);
			}
		}
	}

	void cancel_scheduled(u32 base, u32 count)
	{
		for (u32 k{}; k < count; ++k)
		{
			u32 const r{base + k};
			if (r < pending_free_.size())
			{
				pending_free_[r] = 0;
			}
		}
	}

	void commit_pending()
	{
		ensure_reg_flags();
		for (sz i{}, n{pending_list_.size()}; i != n; ++i)
		{
			u32 const r{pending_list_[i]};
			if (r < pending_free_.size() && pending_free_[r] != 0)
			{
				pending_free_[r] = 0;
				free_regs_[r] = 1;
			}
		}
		pending_list_.clear();
	}

	void release_regs(u32 base, u32 count)
	{
		ensure_reg_flags();
		for (u32 k{}; k < count; ++k)
		{
			u32 const r{base + k};
			if (r < free_regs_.size())
			{
				free_regs_[r] = 1;
			}
			if (r < pending_free_.size())
			{
				pending_free_[r] = 0;
			}
		}
	}

	ctrl_frame &cur_ctrl() throws
	{
		if (ctrl_.size() == 0)
		{
			fail_msg("control stack underflow", body_->body_offset);
		}
		return ctrl_.back();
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
		if (!out.unknown && !out.pinned)
		{
			schedule_free(out.reg, value_reg_count(out.type));
		}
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

	void push_val(valtype t, u32 reg, bool pinned = false) throws
	{
		if (stack_.size() > 1000000u)
		{
			fail_msg("operand stack too deep", body_->body_offset);
		}
		cancel_scheduled(reg, value_reg_count(t));
		stack_.push_back(stack_val{t, reg, false});
		stack_.back().pinned = pinned;
	}

	void truncate_stack(sz height) noexcept
	{
		while (stack_.size() > height)
		{
			stack_val const v{stack_.back()};
			stack_.pop_back();
			if (!v.unknown && !v.pinned)
			{
				schedule_free(v.reg, value_reg_count(v.type));
			}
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
		if (imm == -5)
		{
			results.push_back(valtype::v128);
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

	void append_flat_values(str &out, vec<valtype> const &types, vec<u32> const &bases, bool &first) throws
	{
		for (sz i{}, n{types.size()}; i != n; ++i)
		{
			u32 const lanes{value_reg_count(types[i])};
			for (u32 k{}; k != lanes; ++k)
			{
				if (!first)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, ", ");
				}
				first = false;
				append_reg(out, bases[i] + k);
			}
		}
	}

	str branch_lines(ctrl_frame const &target, vec<u32> const &regs) throws
	{
		str out;
		if (target.is_function)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "return");
			bool first{true};
			if (!regs.is_empty())
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " ");
			}
			append_flat_values(out, target.end_types, regs, first);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
			return out;
		}
		vec<valtype> const &types{target.is_loop ? target.start_types : target.end_types};
		vec<u32> const &dsts{target.is_loop ? target.param_regs : target.result_regs};
		for (sz i{}, n{regs.size() < dsts.size() ? regs.size() : dsts.size()}; i != n; ++i)
		{
			emit_copy_value(out, types[i], dsts[i], regs[i], "  ");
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

	void emit_return_values(vec<valtype> const &types, vec<u32> const &regs) throws
	{
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "return");
		bool first{true};
		if (!regs.is_empty())
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ");
		}
		append_flat_values(line, types, regs, first);
		terminate_line(line);
	}

	void emit_copy_value(str &out, valtype t, u32 dst, u32 src, ::fast_io::string_view indent) throws
	{
		u32 const lanes{value_reg_count(t)};
		for (u32 k{}; k != lanes; ++k)
		{
			if (dst + k == src + k)
			{
				continue;
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, indent);
			append_reg(out, dst + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " = ");
			append_reg(out, src + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "\n");
		}
	}

	void emit_copy_here(valtype t, u32 dst, u32 src) throws
	{
		if (cur_ == -1)
		{
			return;
		}
		u32 const lanes{value_reg_count(t)};
		for (u32 k{}; k != lanes; ++k)
		{
			if (dst + k == src + k)
			{
				continue;
			}
			str line;
			append_reg(line, dst + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, src + k);
			emit_line(line);
		}
	}

	void append_copy_assignments(str &out, valtype t, u32 dst, u32 src) throws
	{
		u32 const lanes{value_reg_count(t)};
		for (u32 k{}; k != lanes; ++k)
		{
			if (dst + k == src + k)
			{
				continue;
			}
			append_reg(out, dst + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " = ");
			append_reg(out, src + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "; ");
		}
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_trap(\"unreachable\")");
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
			u32 const value{static_cast<u32>(ins.imm)};
			u32 const dst{alloc_reg()};
			str line;
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ", value);
			emit_line(line);
			push_val(valtype::i32, dst);
			stack_.back().is_i32_const = true;
			stack_.back().i32_const = value;
			return;
		}
		case 0x42: // i64.const
		{
			u64 const bits{static_cast<u64>(ins.imm)};
			u32 const lo{static_cast<u32>(bits & 0xFFFFFFFFull)};
			u32 const hi{static_cast<u32>((bits >> 32) & 0xFFFFFFFFull)};
			u32 const dst{alloc_regs(2)};
			str line1;
			append_reg(line1, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line1)}, " = ", lo);
			emit_line(line1);
			str line2;
			append_reg(line2, dst + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line2)}, " = ", hi);
			emit_line(line2);
			push_val(valtype::i64, dst);
			return;
		}
		case 0x43: // f32.const
		{
			u32 const bits{static_cast<u32>(static_cast<u64>(ins.imm))};
			u32 const dst{alloc_reg()};
			str line;
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32_from_bits(", bits, ")");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f64_from_bits(", lo, ", ", hi, ")");
			emit_line(line);
			push_val(valtype::f64, dst);
			return;
		}
		default:
			if (ins.op >= 0xFD00u)
			{
				handle_simd(ins);
				return;
			}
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
			f.param_regs[i] = alloc_regs(value_reg_count(params[i]));
			emit_copy_here(params[i], f.param_regs[i], in_regs[i]);
		}
		for (sz i{}, n{params.size()}; i != n; ++i)
		{
			push_val(params[i], f.param_regs[i], true);
		}
		f.result_regs.resize(results.size());
		for (sz i{}, n{results.size()}; i != n; ++i)
		{
			f.result_regs[i] = alloc_regs(value_reg_count(results[i]));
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
			f.param_regs[i] = alloc_regs(value_reg_count(params[i]));
			emit_copy_here(params[i], f.param_regs[i], in_regs[i]);
		}
		for (sz i{}, n{params.size()}; i != n; ++i)
		{
			push_val(params[i], f.param_regs[i], true);
		}
		f.result_regs.resize(results.size());
		for (sz i{}, n{results.size()}; i != n; ++i)
		{
			f.result_regs[i] = alloc_regs(value_reg_count(results[i]));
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
				emit_copy_here(f.end_types[i], f.result_regs[i], regs[i]);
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
			push_val(f.start_types[i], f.param_regs[i], true);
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
				emit_return_values(f.end_types, regs);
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
						append_copy_assignments(blocks_[f.else_block].code, f.end_types[i], f.result_regs[i], f.param_regs[i]);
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
				emit_copy_here(f.end_types[i], f.result_regs[i], regs[i]);
			}
			terminate_jump(f.join_block);
		}
		truncate_stack(f.height);
		ctrl_.pop_back();
		for (sz i{}, n{f.param_regs.size()}; i != n; ++i)
		{
			release_regs(f.param_regs[i], value_reg_count(f.start_types[i]));
		}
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
		vec<u8> pinned(label_types.size());
		if (conditional)
		{
			// Check and collect the values without consuming them on the fallthrough path.
			for (sz i{label_types.size()}; i--;)
			{
				stack_val v;
				pop_expect(label_types[i], ins.src_offset, v);
				regs[i] = v.reg;
				pinned[i] = v.pinned ? 1 : 0;
			}
			for (sz i{}, n{regs.size()}; i != n; ++i)
			{
				push_val(label_types[i], regs[i], pinned[i] != 0);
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
		ctrl_frame const &ff{ctrl_.front()};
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
		u32 const dst{alloc_regs(value_reg_count(rt))};
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
		append_reg(line, cond.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ~= 0 then ");
		append_copy_assignments(line, rt, dst, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "else ");
		append_copy_assignments(line, rt, dst, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "end");
		emit_line(line);
		push_val(rt, dst);
	}

	void handle_local_get(instr const &ins) throws
	{
		if (ins.a >= locals_.size())
		{
			fail_msg("local index out of range", ins.src_offset);
		}
		valtype const t{locals_[ins.a]};
		if (direct_local_alias_[ins.a] != 0)
		{
			push_val(t, local_bases_[ins.a], true);
			return;
		}
		u32 const dst{alloc_regs(value_reg_count(t))};
		emit_copy_here(t, dst, local_bases_[ins.a]);
		push_val(t, dst);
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
		emit_copy_here(t, local_bases_[ins.a], v.reg);
		if (tee)
		{
			push_val(t, v.reg, v.pinned);
		}
	}

	void handle_global_get(instr const &ins) throws
	{
		if (ins.a >= mod_.globals.size())
		{
			fail_msg("global index out of range", ins.src_offset);
		}
		global_desc const &g{mod_.globals[ins.a]};
		u32 const count{value_reg_count(g.type)};
		u32 const dst{alloc_regs(count)};
		u32 const base{global_bases_[ins.a]};
		for (u32 k{}; k != count; ++k)
		{
			str line;
			append_reg(line, dst + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = __G[", base + k, "]");
			emit_line(line);
		}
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
		u32 const count{value_reg_count(g.type)};
		u32 const base{global_bases_[ins.a]};
		for (u32 k{}; k != count; ++k)
		{
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "__G[", base + k, "] = ");
			append_reg(line, v.reg + k);
			emit_line(line);
		}
	}

	u32 emit_effective_address(u32 addr_reg, u64 offset) throws
	{
		if (offset == 0)
		{
			return addr_reg;
		}
		u32 const ea{alloc_reg()};
		str off_line;
		append_reg(off_line, ea);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(off_line)}, " = ");
		append_reg(off_line, addr_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(off_line)}, " + ", offset);
		emit_line(off_line);
		return ea;
	}

	void handle_load(instr const &ins) throws
	{
		if (mod_.memories.size() == 0)
		{
			fail_msg("memory instruction without a memory", ins.src_offset);
		}
		stack_val addr;
		pop_expect(valtype::i32, ins.src_offset, addr);
		u32 const ea{emit_effective_address(addr.reg, ins.offset)};
		u32 const result_regs{(ins.op == 0x29 || (ins.op >= 0x30 && ins.op <= 0x35)) ? 2u : 1u};
		u32 const dst{alloc_regs(result_regs)};
		str line;
		switch (ins.op)
		{
		case 0x28: // i32.load
			if (!memtag_ && no_bounds_check_ && ins.a >= 2)
			{
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = __M[");
				append_reg(line, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 0.25]");
				emit_line(line);
			}
			else if (!memtag_ && no_bounds_check_)
			{
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_read32(__M, ");
				append_reg(line, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
			else if (!memtag_)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
				append_reg(line, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " % 4 == 0 then ");
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = __M[");
				append_reg(line, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 0.25] else ");
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_read32(__M, ");
				append_reg(line, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") end");
				emit_line(line);
			}
			else
			{
				append_reg(line, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_read32(__M, ");
				append_reg(line, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
			push_val(valtype::i32, dst);
			break;
		case 0x29: // i64.load
		{
			str l1;
			append_reg(l1, dst);
			if (!memtag_ && no_bounds_check_ && ins.a >= 2)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = __M[");
				append_reg(l1, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " * 0.25]");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_mem_read32(__M, ");
				append_reg(l1, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			}
			emit_line(l1);
			str l2;
			append_reg(l2, dst + 1);
			if (!memtag_ && no_bounds_check_ && ins.a >= 2)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = __M[");
				append_reg(l2, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " * 0.25 + 1]");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W_mem_read32(__M, ");
				append_reg(l2, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4)");
			}
			emit_line(l2);
			push_val(valtype::i64, dst);
			break;
		}
		case 0x2A: // f32.load
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32_from_bits(W_mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
			emit_line(line);
			push_val(valtype::f32, dst);
			break;
		case 0x2B: // f64.load
			append_reg(line, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f64_from_bits(W_mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "), W_mem_read32(__M, ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + 4))");
			emit_line(line);
			push_val(valtype::f64, dst);
			break;
		case 0x2C: // i32.load8_s
		case 0x2D: // i32.load8_u
		{
			if (!memtag_)
			{
				u32 const tmp{alloc_reg()};
				str l1;
				append_reg(l1, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = ");
				append_reg(l1, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " % 4");
				emit_line(l1);
				str l2;
				append_reg(l2, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = __M[(");
				append_reg(l2, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " - ");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ") * 0.25]");
				emit_line(l2);
				str l3;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, "if ");
				append_reg(l3, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " == 1 then ");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = math.floor(");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " / 256) % 256 elseif ");
				append_reg(l3, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " == 2 then ");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = math.floor(");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " / 65536) % 256 elseif ");
				append_reg(l3, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " == 3 then ");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = math.floor(");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " / 16777216) else ");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = ");
				append_reg(l3, dst);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " % 256 end");
				emit_line(l3);
				if (ins.op == 0x2C)
				{
					str l4;
					append_reg(l4, dst);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l4)}, " = (");
					append_reg(l4, dst);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l4)}, " >= 128) and (");
					append_reg(l4, dst);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l4)}, " + 4294967040) or ");
					append_reg(l4, dst);
					emit_line(l4);
				}
				push_val(valtype::i32, dst);
				break;
			}
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_mem_read8(__M, ");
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4294967040) or ");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_mem_read16(__M, ");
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4294901760) or ");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_mem_read8(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, dst);
			if (ins.op == 0x30)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 128) and (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4294967040) or ");
				append_reg(l2, tmp);
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = ");
				append_reg(l2, tmp);
			}
			emit_line(l2);
			str l3;
			append_reg(l3, dst + 1);
			if (ins.op == 0x30)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = (");
				append_reg(l3, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " >= 128) and 4294967295 or 0");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = 0");
			}
			emit_line(l3);
			push_val(valtype::i64, dst);
			break;
		}
		case 0x32: // i64.load16_s
		case 0x33: // i64.load16_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_mem_read16(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, dst);
			if (ins.op == 0x32)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 32768) and (");
				append_reg(l2, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4294901760) or ");
				append_reg(l2, tmp);
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = ");
				append_reg(l2, tmp);
			}
			emit_line(l2);
			str l3;
			append_reg(l3, dst + 1);
			if (ins.op == 0x32)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = (");
				append_reg(l3, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " >= 32768) and 4294967295 or 0");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = 0");
			}
			emit_line(l3);
			push_val(valtype::i64, dst);
			break;
		}
		case 0x34: // i64.load32_s
		case 0x35: // i64.load32_u
		{
			u32 const tmp{alloc_reg()};
			str l1;
			append_reg(l1, tmp);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_mem_read32(__M, ");
			append_reg(l1, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			append_reg(l2, dst);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = ");
			append_reg(l2, tmp);
			emit_line(l2);
			str l3;
			append_reg(l3, dst + 1);
			if (ins.op == 0x34)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = (");
				append_reg(l3, tmp);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " >= 2147483648) and 4294967295 or 0");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " = 0");
			}
			emit_line(l3);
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
		u32 const ea{emit_effective_address(addr.reg, ins.offset)};
		if (vtype == valtype::i64)
		{
			if (ins.op == 0x37)
			{
				if (!memtag_ && no_bounds_check_ && ins.a >= 2)
				{
					str l1;
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, "__M[");
					append_reg(l1, ea);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " * 0.25] = ");
					append_reg(l1, val.reg);
					emit_line(l1);
					str l2;
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "__M[");
					append_reg(l2, ea);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " * 0.25 + 1] = ");
					append_reg(l2, val.reg + 1);
					emit_line(l2);
				}
				else
				{
					str l1;
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, "W_mem_write32(__M, ");
					append_reg(l1, ea);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ", ");
					append_reg(l1, val.reg);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
					emit_line(l1);
					str l2;
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "W_mem_write32(__M, ");
					append_reg(l2, ea);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " + 4, ");
					append_reg(l2, val.reg + 1);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ")");
					emit_line(l2);
				}
			}
			else if (ins.op == 0x3C)
			{
				str l;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write8(__M, ");
				append_reg(l, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ")");
				emit_line(l);
			}
			else if (ins.op == 0x3D)
			{
				str l;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write16(__M, ");
				append_reg(l, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ")");
				emit_line(l);
			}
			else
			{
				str l;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write32(__M, ");
				append_reg(l, ea);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, val.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ")");
				emit_line(l);
			}
		}
		else if (vtype == valtype::f32)
		{
			str l;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write32(__M, ");
			append_reg(l, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", W_f32_to_bits(");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_f64_to_bits(");
			append_reg(l1, val.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
			str l2;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "W_mem_write32(__M, ");
			append_reg(l2, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", ");
			append_reg(l2, lo);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ")");
			emit_line(l2);
			str l3;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, "W_mem_write32(__M, ");
			append_reg(l3, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, " + 4, ");
			append_reg(l3, hi);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l3)}, ")");
			emit_line(l3);
		}
		else if (ins.op == 0x36 && !memtag_ && no_bounds_check_ && ins.a >= 2)
		{
			str l;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "__M[");
			append_reg(l, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " * 0.25] = ");
			append_reg(l, val.reg);
			emit_line(l);
		}
		else
		{
			str l;
			if (ins.op == 0x3A)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write8(__M, ");
			}
			else if (ins.op == 0x3B)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write16(__M, ");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "W_mem_write32(__M, ");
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_mem_init_range(__M, ");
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_mem_copy(__M, ");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_mem_fill(__M, ");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = math.floor(__M.len / 65536)");
			emit_line(line);
			push_val(valtype::i32, dst);
		}
		else
		{
			stack_val delta;
			pop_expect(valtype::i32, ins.src_offset, delta);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_grow(__M, ");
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
			res_regs[i] = alloc_regs(value_reg_count(ft.results[i]));
		}
		str line;
		if (res_regs.size() != 0)
		{
			bool first{true};
			append_flat_values(line, ft.results, res_regs, first);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "F[", ins.a, "](");
		{
			bool first{true};
			append_flat_values(line, ft.params, arg_regs, first);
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
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_u32(");
		append_reg(l1, index_val.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
		emit_line(l1);
		str l2;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, "if ");
		append_reg(l2, idx_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= __T[", ins.b, "].size then W_trap(\"undefined element\") end");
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
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l4)}, " == nil then W_trap(\"uninitialized element\") end");
		emit_line(l4);
		str l5;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l5)}, "if __FT[");
		append_reg(l5, fi_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l5)}, "] ~= ", canon_[ins.a], " then W_trap(\"indirect call type mismatch\") end");
		emit_line(l5);
		vec<u32> res_regs(ft.results.size());
		for (sz i{}, n{res_regs.size()}; i != n; ++i)
		{
			res_regs[i] = alloc_regs(value_reg_count(ft.results[i]));
		}
		str line;
		if (res_regs.size() != 0)
		{
			bool first{true};
			append_flat_values(line, ft.results, res_regs, first);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "F[");
		append_reg(line, fi_reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "](");
		{
			bool first{true};
			append_flat_values(line, ft.params, arg_regs, first);
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		for (sz i{}, n{res_regs.size()}; i != n; ++i)
		{
			push_val(ft.results[i], res_regs[i]);
		}
	}

	void gen_i32_addsub(bool is_sub, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::i32, off, b);
		stack_val a;
		pop_expect(valtype::i32, off, a);
		u32 const d{alloc_reg()};
		{
			str line;
			append_reg(line, d);
			if (is_sub)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, a.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " - ");
				append_reg(line, b.reg);
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, a.reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ");
				append_reg(line, b.reg);
			}
			emit_line(line);
		}
		{
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
			append_reg(line, d);
			if (is_sub)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " < 0 then ");
				append_reg(line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + 4294967296 end");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " >= 4294967296 then ");
				append_reg(line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " - 4294967296 end");
			}
			emit_line(line);
		}
		push_val(valtype::i32, d);
	}

	void gen_binop(valtype in, valtype out, ::fast_io::string_view fn, sz off) throws
	{
		if (in == valtype::i64)
		{
			gen_i64_binop(fn, off);
			return;
		}
		stack_val b;
		pop_expect(in, off, b);
		stack_val a;
		pop_expect(in, off, a);
		if (in == valtype::i32 && out == valtype::i32 && fn == "imul")
		{
			stack_val const *cval{};
			stack_val const *other{};
			if (a.is_i32_const && !b.is_i32_const)
			{
				cval = __builtin_addressof(a);
				other = __builtin_addressof(b);
			}
			else if (b.is_i32_const && !a.is_i32_const)
			{
				cval = __builtin_addressof(b);
				other = __builtin_addressof(a);
			}
			if (cval != nullptr && (cval->i32_const <= 2097152u || cval->i32_const >= 4294967296u - 2097152u))
			{
				i32 const mul_const{static_cast<i32>(cval->i32_const >= 2147483648u ? cval->i32_const - 4294967296u : cval->i32_const)};
				u32 const d{alloc_reg()};
				str line;
				append_reg(line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, other->reg);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * ", mul_const);
				emit_line(line);
				str mod_line;
				append_reg(mod_line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(mod_line)}, " = ");
				append_reg(mod_line, d);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(mod_line)}, " % 4294967296");
				emit_line(mod_line);
				push_val(out, d);
				return;
			}
			u32 const d{alloc_reg()};
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " <= 2097152 or ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " <= 2097152 then ");
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") % 4294967296 else ");
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_imul(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") end");
			emit_line(line);
			push_val(out, d);
			return;
		}
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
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
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		if (!(fn == "shr_s" || fn == "rotl" || fn == "rotr"))
		{
			str norm;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(norm)}, "if ");
			append_reg(norm, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(norm)}, " < 0 then ");
			append_reg(norm, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(norm)}, " = ");
			append_reg(norm, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(norm)}, " + 4294967296 end");
			emit_line(norm);
		}
		push_val(valtype::i32, d);
	}

	void gen_unop(valtype in, valtype out, ::fast_io::string_view fn, sz off) throws
	{
		if (in == valtype::i64)
		{
			gen_i64_unop(fn, off);
			return;
		}
		if (out == valtype::i64)
		{
			gen_to_i64(in, fn, off);
			return;
		}
		stack_val a;
		pop_expect(in, off, a);
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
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
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", outer, "(W_", fn, "(");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_f32(");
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
		if (is_unsigned || op == "==" || op == "~=")
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ", op, " ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") and 1 or 0");
		}
		else
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ((");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ", op, " ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") ~= ((");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " >= 2147483648) ~= (");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " >= 2147483648))) and 1 or 0");
		}
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void emit_i64_mul_inline(stack_val const &a, stack_val const &b, u32 d) throws
	{
		u32 const s0{alloc_reg()};
		u32 const s1{alloc_reg()};
		u32 const s2{alloc_reg()};
		u32 const s3{alloc_reg()};
		u32 const s4{alloc_reg()};
		u32 const s5{alloc_reg()};
		u32 const s6{alloc_reg()};
		u32 const s7{alloc_reg()};
		u32 const s8{alloc_reg()};
		u32 const s9{alloc_reg()};
		u32 const s10{alloc_reg()};
		u32 const s11{alloc_reg()};
		str code;
		append_reg(code, s0);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 67108864\n");
		append_reg(code, s1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = (");
		append_reg(code, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " - ");
		append_reg(code, s0);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ") / 67108864 + (");
		append_reg(code, a.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 1048576) * 64\n");
		append_reg(code, s2);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = math.floor(");
		append_reg(code, a.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " / 1048576)\n");
		append_reg(code, s3);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 67108864\n");
		append_reg(code, s4);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = (");
		append_reg(code, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " - ");
		append_reg(code, s3);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ") / 67108864 + (");
		append_reg(code, b.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 1048576) * 64\n");
		append_reg(code, s5);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = math.floor(");
		append_reg(code, b.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " / 1048576)\n");
		append_reg(code, s6);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s0);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " * ");
		append_reg(code, s3);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "\n");
		append_reg(code, s7);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s6);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 67108864\n");
		append_reg(code, s8);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s0);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " * ");
		append_reg(code, s4);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + ");
		append_reg(code, s1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " * ");
		append_reg(code, s3);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + math.floor(");
		append_reg(code, s6);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " / 67108864)\n");
		append_reg(code, s9);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s8);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 67108864\n");
		append_reg(code, s10);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s0);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " * ");
		append_reg(code, s5);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + ");
		append_reg(code, s1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " * ");
		append_reg(code, s4);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + ");
		append_reg(code, s2);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " * ");
		append_reg(code, s3);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + math.floor(");
		append_reg(code, s8);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " / 67108864)\n");
		append_reg(code, s11);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s10);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 67108864\n");
		append_reg(code, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
		append_reg(code, s7);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + (");
		append_reg(code, s9);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 64) * 67108864\n");
		append_reg(code, d + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = math.floor(");
		append_reg(code, s9);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " / 64) + (");
		append_reg(code, s11);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 4096) * 1048576");
		emit_line(code);
	}

	void gen_i64_binop(::fast_io::string_view fn, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::i64, off, b);
		stack_val a;
		pop_expect(valtype::i64, off, a);
		u32 const d{alloc_regs(2)};
		if (fn == "i64_add")
		{
			str l;
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " + ");
			append_reg(l, b.reg);
			emit_line(l);
			l = str{};
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " + ");
			append_reg(l, b.reg + 1);
			emit_line(l);
			l = str{};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "if ");
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " >= 4294967296 then ");
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " - 4294967296; ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " + 1 end");
			emit_line(l);
			l = str{};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "if ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " >= 4294967296 then ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " - 4294967296 end");
			emit_line(l);
			push_val(valtype::i64, d);
			return;
		}
		if (fn == "i64_sub")
		{
			str l;
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " - ");
			append_reg(l, b.reg);
			emit_line(l);
			l = str{};
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " - ");
			append_reg(l, b.reg + 1);
			emit_line(l);
			l = str{};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "if ");
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " < 0 then ");
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " + 4294967296; ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " - 1 end");
			emit_line(l);
			l = str{};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "if ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " < 0 then ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
			append_reg(l, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " + 4294967296 end");
			emit_line(l);
			push_val(valtype::i64, d);
			return;
		}
		if (fn == "i64_band" || fn == "i64_bor" || fn == "i64_bxor")
		{
			::fast_io::string_view const wfn{fn == "i64_band" ? "W_band" : (fn == "i64_bor" ? "W_bor" : "W_bxor"),
											fn == "i64_band" ? 6u : (fn == "i64_bor" ? 5u : 6u)};
			for (u32 lane{}; lane != 2; ++lane)
			{
				str l;
				append_reg(l, d + lane);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ", wfn, "(");
				append_reg(l, a.reg + lane);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, ", ");
				append_reg(l, b.reg + lane);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, "); if ");
				append_reg(l, d + lane);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " < 0 then ");
				append_reg(l, d + lane);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " = ");
				append_reg(l, d + lane);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l)}, " + 4294967296 end");
				emit_line(l);
			}
			push_val(valtype::i64, d);
			return;
		}
		if (fn == "i64_mul")
		{
			emit_i64_mul_inline(a, b, d);
			push_val(valtype::i64, d);
			return;
		}
		if (fn == "i64_shl")
		{
			u32 const c{alloc_reg()};
			u32 const x{alloc_reg()};
			u32 const y{alloc_reg()};
			str code;
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 64\nif ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " == 0 then ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "; ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "\nelseif ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 32 then\n");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shl(");
			append_reg(code, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "); if ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\n");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shl(");
			append_reg(code, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "); if ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\n");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shr_u(");
			append_reg(code, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", 32 - ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "); if ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\n");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "; if ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " >= 4294967296 then ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " - 4294967296 end\nelse\n");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = 0; ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shl(");
			append_reg(code, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " - 32); if ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\nend");
			emit_line(code);
			push_val(valtype::i64, d);
			return;
		}
		if (fn == "i64_shr_u")
		{
			u32 const c{alloc_reg()};
			u32 const x{alloc_reg()};
			u32 const y{alloc_reg()};
			str code;
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " % 64\nif ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " == 0 then ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "; ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "\nelseif ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 32 then\n");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shr_u(");
			append_reg(code, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "); if ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\n");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shl(");
			append_reg(code, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", 32 - ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "); if ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\n");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, x);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + ");
			append_reg(code, y);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "; if ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " >= 4294967296 then ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " - 4294967296 end\n");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shr_u(");
			append_reg(code, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, "); if ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end\nelse\n");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = W_shr_u(");
			append_reg(code, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, ", ");
			append_reg(code, c);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " - 32); if ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " < 0 then ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = ");
			append_reg(code, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " + 4294967296 end; ");
			append_reg(code, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(code)}, " = 0\nend");
			emit_line(code);
			push_val(valtype::i64, d);
			return;
		}
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, d + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, a.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(valtype::i64, d);
	}
	void gen_i64_unop(::fast_io::string_view fn, sz off) throws
	{
		stack_val a;
		pop_expect(valtype::i64, off, a);
		u32 const d{alloc_regs(2)};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, d + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, a.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(valtype::i64, d);
	}

	void gen_to_i64(valtype in, ::fast_io::string_view fn, sz off) throws
	{
		stack_val a;
		pop_expect(in, off, a);
		u32 const d{alloc_regs(2)};
		if (fn == "i64_extend_u")
		{
			str l1;
			append_reg(l1, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = ");
			append_reg(l1, a.reg);
			emit_line(l1);
			str l2;
			append_reg(l2, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = 0");
			emit_line(l2);
			push_val(valtype::i64, d);
			return;
		}
		if (fn == "i64_extend_s")
		{
			str l1;
			append_reg(l1, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = ");
			append_reg(l1, a.reg);
			emit_line(l1);
			str l2;
			append_reg(l2, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = (");
			append_reg(l2, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " >= 2147483648) and 4294967295 or 0");
			emit_line(l2);
			push_val(valtype::i64, d);
			return;
		}
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, d + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(valtype::i64, d);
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
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
		append_reg(line, a.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, a.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
		append_reg(line, b.reg + 1);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
		emit_line(line);
		push_val(valtype::i32, d);
	}

	void gen_const_i32(u32 value, sz off) throws
	{
		(void)off;
		u32 const d{alloc_reg()};
		str line;
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ", value);
		emit_line(line);
		push_val(valtype::i32, d);
		stack_.back().is_i32_const = true;
		stack_.back().i32_const = value;
	}

	u32 pop_i32_reg(sz off) throws
	{
		stack_val v;
		pop_expect(valtype::i32, off, v);
		return v.reg;
	}

	void gen_memtag_call(::fast_io::string_view fn, vec<u32> const &args, bool has_result, bool with_mem,
						 bool with_rng) throws
	{
		u32 const dst{has_result ? alloc_reg() : 0u};
		str line;
		::fast_io::ostring_ref_fast_io writer{__builtin_addressof(line)};
		if (has_result)
		{
			append_reg(line, dst);
			::fast_io::io::print(writer, " = ");
		}
		::fast_io::io::print(writer, "W_", fn, "(");
		bool first{true};
		if (with_mem)
		{
			::fast_io::io::print(writer, "__M");
			first = false;
		}
		if (with_rng)
		{
			if (!first)
			{
				::fast_io::io::print(writer, ", ");
			}
			::fast_io::io::print(writer, "__memtag_random");
			first = false;
		}
		for (u32 const reg : args)
		{
			if (!first)
			{
				::fast_io::io::print(writer, ", ");
			}
			first = false;
			append_reg(line, reg);
		}
		::fast_io::io::print(writer, ")");
		emit_line(line);
		if (has_result)
		{
			push_val(valtype::i32, dst);
		}
	}

	void gen_memtag_zero(u32 ptr_reg, u32 n_reg) throws
	{
		vec<u32> args;
		args.push_back(ptr_reg);
		args.push_back(n_reg);
		gen_memtag_call("memtag_zero", args, false, true, false);
	}

	void handle_memtag(instr const &ins) throws
	{
		sz const off{ins.src_offset};
		if (ins.a >= mod_.memories.size())
		{
			fail_msg("memtag memory index out of range", off);
		}
		switch (ins.op)
		{
		case 0xFC20: // memtag.status
			gen_const_i32(memtag_ ? 1 : 0, off);
			return;
		case 0xFC21: // memtag.extract
		{
			u32 const p{pop_i32_reg(off)};
			if (!memtag_)
			{
				gen_const_i32(0, off);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				gen_memtag_call("memtag_extract", args, true, false, false);
			}
			return;
		}
		case 0xFC22: // memtag.insert
		{
			u32 const tag{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			if (!memtag_)
			{
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				args.push_back(tag);
				gen_memtag_call("memtag_insert", args, true, false, false);
			}
			return;
		}
		case 0xFC23: // memtag.tagbits
			gen_const_i32(memtag_ ? 4 : 0, off);
			return;
		case 0xFC24: // memtag.startbit
			gen_const_i32(memtag_ ? 28 : 32, off);
			return;
		case 0xFC25: // memtag.copy
		{
			u32 const src{pop_i32_reg(off)};
			u32 const dst{pop_i32_reg(off)};
			if (!memtag_)
			{
				push_val(valtype::i32, dst);
			}
			else
			{
				vec<u32> args;
				args.push_back(dst);
				args.push_back(src);
				gen_memtag_call("memtag_copy", args, true, false, false);
			}
			return;
		}
		case 0xFC26: // memtag.sub
		{
			u32 const b{pop_i32_reg(off)};
			u32 const a{pop_i32_reg(off)};
			vec<u32> args;
			args.push_back(a);
			args.push_back(b);
			if (memtag_)
			{
				gen_memtag_call("memtag_sub", args, true, false, false);
			}
			else
			{
				gen_memtag_call("isub", args, true, false, false);
			}
			return;
		}
		case 0xFC27: // memtag.load
		{
			u32 const p{pop_i32_reg(off)};
			if (!memtag_)
			{
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				gen_memtag_call("memtag_load", args, true, true, false);
			}
			return;
		}
		case 0xFC28: // memtag.untag
		{
			u32 const p{pop_i32_reg(off)};
			if (!memtag_)
			{
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				gen_memtag_call("memtag_untag", args, true, false, false);
			}
			return;
		}
		case 0xFC29: // memtag.untagstore
		case 0xFC2A: // memtag.untagstorez
		{
			u32 const n{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			bool const zeroing{ins.op == 0xFC2A};
			if (!memtag_)
			{
				if (zeroing)
				{
					gen_memtag_zero(p, n);
				}
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				args.push_back(n);
				if (zeroing)
				{
					gen_memtag_call("memtag_untagstorez", args, true, true, false);
				}
				else
				{
					gen_memtag_call("memtag_untagstore", args, true, true, false);
				}
			}
			return;
		}
		case 0xFC2B: // memtag.store
		case 0xFC2C: // memtag.storez
		{
			u32 const n{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			bool const zeroing{ins.op == 0xFC2C};
			if (!memtag_)
			{
				if (zeroing)
				{
					gen_memtag_zero(p, n);
				}
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				args.push_back(n);
				if (zeroing)
				{
					gen_memtag_call("memtag_storez", args, false, true, false);
				}
				else
				{
					gen_memtag_call("memtag_store", args, false, true, false);
				}
			}
			return;
		}
		case 0xFC2D: // memtag.random
		{
			u32 const p{pop_i32_reg(off)};
			if (!memtag_)
			{
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				gen_memtag_call("memtag_random", args, true, false, true);
			}
			return;
		}
		case 0xFC2E: // memtag.randomstore
		case 0xFC2F: // memtag.randomstorez
		{
			u32 const n{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			bool const zeroing{ins.op == 0xFC2F};
			if (!memtag_)
			{
				if (zeroing)
				{
					gen_memtag_zero(p, n);
				}
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				args.push_back(n);
				if (zeroing)
				{
					gen_memtag_call("memtag_randomstorez", args, true, true, true);
				}
				else
				{
					gen_memtag_call("memtag_randomstore", args, true, true, true);
				}
			}
			return;
		}
		case 0xFC33: // memtag.add
		{
			u32 const tag_off{pop_i32_reg(off)};
			u32 const addr_off{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			vec<u32> args;
			args.push_back(p);
			args.push_back(addr_off);
			if (!memtag_)
			{
				gen_memtag_call("iadd", args, true, false, false);
			}
			else
			{
				args.push_back(tag_off);
				gen_memtag_call("memtag_add", args, true, false, false);
			}
			return;
		}
		case 0xFC36: // memtag.hint
		{
			u32 const idx{pop_i32_reg(off)};
			u32 const h{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			if (!memtag_)
			{
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				args.push_back(h);
				args.push_back(idx);
				gen_memtag_call("memtag_hint", args, true, false, false);
			}
			return;
		}
		case 0xFC37: // memtag.hintstore
		case 0xFC38: // memtag.hintstorez
		{
			u32 const idx{pop_i32_reg(off)};
			u32 const h{pop_i32_reg(off)};
			u32 const n{pop_i32_reg(off)};
			u32 const p{pop_i32_reg(off)};
			bool const zeroing{ins.op == 0xFC38};
			if (!memtag_)
			{
				if (zeroing)
				{
					gen_memtag_zero(p, n);
				}
				push_val(valtype::i32, p);
			}
			else
			{
				vec<u32> args;
				args.push_back(p);
				args.push_back(n);
				args.push_back(h);
				args.push_back(idx);
				if (zeroing)
				{
					gen_memtag_call("memtag_hintstorez", args, true, true, false);
				}
				else
				{
					gen_memtag_call("memtag_hintstore", args, true, true, false);
				}
			}
			return;
		}
		default:
			break;
		}
	}

	void emit_u32_fix_negative(u32 d) throws
	{
		str line;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " < 0 then ");
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
		append_reg(line, d);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + 4294967296 end");
		emit_line(line);
	}

	void gen_v128_bitop(::fast_io::string_view fn, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::v128, off, b);
		stack_val a;
		pop_expect(valtype::v128, off, a);
		u32 const d{alloc_regs(4)};
		for (u32 k{}; k != 4; ++k)
		{
			str line;
			append_reg(line, d + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
			append_reg(line, a.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			emit_u32_fix_negative(d + k);
		}
		push_val(valtype::v128, d);
	}

	void gen_v128_i32_addsub(bool is_sub, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::v128, off, b);
		stack_val a;
		pop_expect(valtype::v128, off, a);
		u32 const d{alloc_regs(4)};
		for (u32 k{}; k != 4; ++k)
		{
			str line;
			append_reg(line, d + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, a.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, is_sub ? " - " : " + ");
			append_reg(line, b.reg + k);
			emit_line(line);
			str wrap;
			if (is_sub)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, "if ");
				append_reg(wrap, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, " < 0 then ");
				append_reg(wrap, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, " = ");
				append_reg(wrap, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, " + 4294967296 end");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, "if ");
				append_reg(wrap, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, " >= 4294967296 then ");
				append_reg(wrap, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, " = ");
				append_reg(wrap, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(wrap)}, " - 4294967296 end");
			}
			emit_line(wrap);
		}
		push_val(valtype::v128, d);
	}

	void gen_v128_i8x16_cmp(::fast_io::string_view fn, sz off) throws
	{
		stack_val b;
		pop_expect(valtype::v128, off, b);
		stack_val a;
		pop_expect(valtype::v128, off, a);
		u32 const d{alloc_regs(4)};
		for (u32 k{}; k != 4; ++k)
		{
			str line;
			append_reg(line, d + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i8x16_", fn, "(");
			append_reg(line, a.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
		}
		push_val(valtype::v128, d);
	}

	void gen_v128_i32_mul(sz off) throws
	{
		stack_val b;
		pop_expect(valtype::v128, off, b);
		stack_val a;
		pop_expect(valtype::v128, off, a);
		u32 const d{alloc_regs(4)};
		for (u32 k{}; k != 4; ++k)
		{
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
			append_reg(line, a.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " <= 2097152 or ");
			append_reg(line, b.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " <= 2097152 then ");
			append_reg(line, d + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			append_reg(line, a.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * ");
			append_reg(line, b.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") % 4294967296 else ");
			append_reg(line, d + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_imul_u(");
			append_reg(line, a.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg + k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") end");
			emit_line(line);
		}
		push_val(valtype::v128, d);
	}

	void handle_v128_load(instr const &ins) throws
	{
		if (mod_.memories.size() == 0)
		{
			fail_msg("SIMD memory instruction without a memory", ins.src_offset);
		}
		stack_val addr;
		pop_expect(valtype::i32, ins.src_offset, addr);
		u32 const ea{emit_effective_address(addr.reg, ins.offset)};
		u32 const d{alloc_regs(4)};
		if (!memtag_ && no_bounds_check_ && ins.a >= 2)
		{
			u32 const cell{alloc_reg()};
			str l0;
			append_reg(l0, cell);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l0)}, " = ");
			append_reg(l0, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l0)}, " * 0.25");
			emit_line(l0);
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = __M[");
				append_reg(line, cell);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "]");
				emit_line(line);
			}
		}
		else if (!memtag_ && no_bounds_check_)
		{
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_read32(__M, ");
				append_reg(line, ea);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k * 4);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
		}
		else if (!memtag_)
		{
			u32 const cell{alloc_reg()};
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " % 4 == 0 then ");
			append_reg(line, cell);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 0.25; ");
			for (u32 k{}; k != 4; ++k)
			{
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = __M[");
				append_reg(line, cell);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "]; ");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "else ");
			for (u32 k{}; k != 4; ++k)
			{
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_read32(__M, ");
				append_reg(line, ea);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k * 4);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "); ");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "end");
			emit_line(line);
		}
		else
		{
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_mem_read32(__M, ");
				append_reg(line, ea);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k * 4);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
		}
		push_val(valtype::v128, d);
	}

	void handle_v128_store(instr const &ins) throws
	{
		if (mod_.memories.size() == 0)
		{
			fail_msg("SIMD memory instruction without a memory", ins.src_offset);
		}
		stack_val val;
		pop_expect(valtype::v128, ins.src_offset, val);
		stack_val addr;
		pop_expect(valtype::i32, ins.src_offset, addr);
		u32 const ea{emit_effective_address(addr.reg, ins.offset)};
		if (!memtag_ && no_bounds_check_ && ins.a >= 2)
		{
			u32 const cell{alloc_reg()};
			str l0;
			append_reg(l0, cell);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l0)}, " = ");
			append_reg(l0, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l0)}, " * 0.25");
			emit_line(l0);
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "__M[");
				append_reg(line, cell);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "] = ");
				append_reg(line, val.reg + k);
				emit_line(line);
			}
		}
		else if (!memtag_ && no_bounds_check_)
		{
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_mem_write32(__M, ");
				append_reg(line, ea);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k * 4);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				append_reg(line, val.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
		}
		else if (!memtag_)
		{
			u32 const cell{alloc_reg()};
			str line;
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "if ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " % 4 == 0 then ");
			append_reg(line, cell);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, ea);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 0.25; ");
			for (u32 k{}; k != 4; ++k)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "__M[");
				append_reg(line, cell);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "] = ");
				append_reg(line, val.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "; ");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "else ");
			for (u32 k{}; k != 4; ++k)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_mem_write32(__M, ");
				append_reg(line, ea);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k * 4);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				append_reg(line, val.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "); ");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "end");
			emit_line(line);
		}
		else
		{
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_mem_write32(__M, ");
				append_reg(line, ea);
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ", k * 4);
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				append_reg(line, val.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
				emit_line(line);
			}
		}
	}

	void handle_i8x16_shuffle(instr const &ins) throws
	{
		stack_val b;
		pop_expect(valtype::v128, ins.src_offset, b);
		stack_val a;
		pop_expect(valtype::v128, ins.src_offset, a);
		for (u32 i{}; i != 16; ++i)
		{
			if (ins.simd[i] >= 32)
			{
				fail_msg("i8x16.shuffle lane index out of range", ins.src_offset);
			}
		}
		bool direct{true};
		for (u32 j{}; j != 4; ++j)
		{
			u32 const base{ins.simd[j * 4]};
			if ((base % 4) != 0)
			{
				direct = false;
				break;
			}
			for (u32 t{}; t != 4; ++t)
			{
				if (ins.simd[j * 4 + t] != base + t)
				{
					direct = false;
					break;
				}
			}
			if (!direct)
			{
				break;
			}
		}
		u32 const d{alloc_regs(4)};
		if (direct)
		{
			for (u32 j{}; j != 4; ++j)
			{
				u32 const idx{ins.simd[j * 4]};
				u32 const src_base{idx < 16 ? a.reg : b.reg};
				u32 const lane{(idx % 16) / 4};
				str line;
				append_reg(line, d + j);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, src_base + lane);
				emit_line(line);
			}
		}
		else
		{
			for (u32 j{}; j != 4; ++j)
			{
				str line;
				append_reg(line, d + j);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				for (u32 k{}; k != 4; ++k)
				{
					u32 const idx{ins.simd[j * 4 + k]};
					u32 const src_base{idx < 16 ? a.reg : b.reg};
					u32 const lane{(idx % 16) / 4};
					u32 const boff{idx % 4};
					if (k != 0)
					{
						::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ");
					}
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "W_simd_byte(");
					append_reg(line, src_base + lane);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ", boff, ")");
					if (k == 1)
					{
						::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 256");
					}
					else if (k == 2)
					{
						::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 65536");
					}
					else if (k == 3)
					{
						::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " * 16777216");
					}
				}
				emit_line(line);
			}
		}
		push_val(valtype::v128, d);
	}

	void handle_simd(instr const &ins) throws
	{
		sz const off{ins.src_offset};
		switch (ins.op)
		{
		case 0xFD00:
			handle_v128_load(ins);
			return;
		case 0xFD0B:
			handle_v128_store(ins);
			return;
		case 0xFD0C: // v128.const
		{
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				u32 const bits{static_cast<u32>(ins.simd[k * 4]) | (static_cast<u32>(ins.simd[k * 4 + 1]) << 8) |
							   (static_cast<u32>(ins.simd[k * 4 + 2]) << 16) |
							   (static_cast<u32>(ins.simd[k * 4 + 3]) << 24)};
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ", bits);
				emit_line(line);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD0D:
			handle_i8x16_shuffle(ins);
			return;
		case 0xFD0F: // i8x16.splat
		{
			stack_val v;
			pop_expect(valtype::i32, off, v);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				if (v.is_i32_const)
				{
					u32 const byte{v.i32_const % 256u};
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ", byte * 16843009u);
				}
				else if (k == 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
					append_reg(line, v.reg);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " % 256) * 16843009");
				}
				else
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
					append_reg(line, d);
				}
				emit_line(line);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD11: // i32x4.splat
		{
			stack_val v;
			pop_expect(valtype::i32, off, v);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, v.reg);
				emit_line(line);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD23:
			gen_v128_i8x16_cmp("eq", off);
			return;
		case 0xFD24:
			gen_v128_i8x16_cmp("ne", off);
			return;
		case 0xFD25:
			gen_v128_i8x16_cmp("lt_s", off);
			return;
		case 0xFD26:
			gen_v128_i8x16_cmp("lt_u", off);
			return;
		case 0xFD27:
			gen_v128_i8x16_cmp("gt_s", off);
			return;
		case 0xFD28:
			gen_v128_i8x16_cmp("gt_u", off);
			return;
		case 0xFD29:
			gen_v128_i8x16_cmp("le_s", off);
			return;
		case 0xFD2A:
			gen_v128_i8x16_cmp("le_u", off);
			return;
		case 0xFD2B:
			gen_v128_i8x16_cmp("ge_s", off);
			return;
		case 0xFD2C:
			gen_v128_i8x16_cmp("ge_u", off);
			return;
		case 0xFD1B: // i32x4.extract_lane
		{
			if (ins.c >= 4)
			{
				fail_msg("i32x4.extract_lane lane index out of range", off);
			}
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, a.reg + ins.c);
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xFD1C: // i32x4.replace_lane
		{
			if (ins.c >= 4)
			{
				fail_msg("i32x4.replace_lane lane index out of range", off);
			}
			stack_val v;
			pop_expect(valtype::i32, off, v);
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
				append_reg(line, k == ins.c ? v.reg : a.reg + k);
				emit_line(line);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD64: // i8x16.bitmask
		{
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i8x16_bitmask(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 2);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 3);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xFD4D: // v128.not
		{
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = 4294967295 - ");
				append_reg(line, a.reg + k);
				emit_line(line);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD4E:
			gen_v128_bitop("band", off);
			return;
		case 0xFD4F: // v128.andnot
		{
			stack_val b;
			pop_expect(valtype::v128, off, b);
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_band(");
				append_reg(line, a.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", W_bnot(");
				append_reg(line, b.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
				emit_line(line);
				emit_u32_fix_negative(d + k);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD50:
			gen_v128_bitop("bor", off);
			return;
		case 0xFD51:
			gen_v128_bitop("bxor", off);
			return;
		case 0xFD52: // v128.bitselect
		{
			stack_val c;
			pop_expect(valtype::v128, off, c);
			stack_val b;
			pop_expect(valtype::v128, off, b);
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				u32 const t{alloc_reg()};
				str l1;
				append_reg(l1, t);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_band(");
				append_reg(l1, a.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ", ");
				append_reg(l1, c.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
				emit_line(l1);
				str l2;
				append_reg(l2, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W_bor(");
				append_reg(l2, t);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", W_band(");
				append_reg(l2, b.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", W_bnot(");
				append_reg(l2, c.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ")))");
				emit_line(l2);
				emit_u32_fix_negative(d + k);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFD53: // v128.any_true
		{
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			for (u32 k{}; k != 4; ++k)
			{
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " or ");
				}
				append_reg(line, a.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ~= 0");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") and 1 or 0");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xFDA1: // i32x4.neg
		{
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_regs(4)};
			for (u32 k{}; k != 4; ++k)
			{
				str line;
				append_reg(line, d + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = 0 - ");
				append_reg(line, a.reg + k);
				emit_line(line);
				emit_u32_fix_negative(d + k);
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFDA3: // i32x4.all_true
		{
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = (");
			for (u32 k{}; k != 4; ++k)
			{
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " and ");
				}
				append_reg(line, a.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " ~= 0");
			}
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ") and 1 or 0");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xFDA4: // i32x4.bitmask
		{
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_reg()};
			str line;
			append_reg(line, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			for (u32 k{}; k != 4; ++k)
			{
				if (k != 0)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " + ");
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "(");
				append_reg(line, a.reg + k);
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " >= 2147483648 and ", (1u << k), " or 0)");
			}
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xFDAB: // i32x4.shl
		case 0xFDAC: // i32x4.shr_s
		case 0xFDAD: // i32x4.shr_u
		{
			stack_val count;
			pop_expect(valtype::i32, off, count);
			stack_val a;
			pop_expect(valtype::v128, off, a);
			u32 const d{alloc_regs(4)};
			if (ins.op == 0xFDAC)
			{
				for (u32 k{}; k != 4; ++k)
				{
					str l2;
					append_reg(l2, d + k);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, " = W_shr_s(");
					append_reg(l2, a.reg + k);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ", ");
					append_reg(l2, count.reg);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l2)}, ")");
					emit_line(l2);
				}
			}
			else
			{
				::fast_io::string_view fn{"shl"};
				if (ins.op == 0xFDAD)
				{
					fn = "shr_u";
				}
				for (u32 k{}; k != 4; ++k)
				{
					str line;
					append_reg(line, d + k);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_", fn, "(");
					append_reg(line, a.reg + k);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
					append_reg(line, count.reg);
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
					emit_line(line);
					emit_u32_fix_negative(d + k);
				}
			}
			push_val(valtype::v128, d);
			return;
		}
		case 0xFDAE:
			gen_v128_i32_addsub(false, off);
			return;
		case 0xFDB1:
			gen_v128_i32_addsub(true, off);
			return;
		case 0xFDB5:
			gen_v128_i32_mul(off);
			return;
		default:
			fail(::fast_io::concat_fast_io("unsupported SIMD instruction opcode 0xfd subopcode ",
										   static_cast<u32>(ins.op) - 0xFD00u),
				 off);
		}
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " == 0 and ");
			append_reg(line, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " == 0) and 1 or 0");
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
			gen_i32_addsub(false, off);
			return;
		case 0x6B:
			gen_i32_addsub(true, off);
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, a.reg);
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32(W_i32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, "))");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32(W_i64_to_f64_s(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32(W_i64_to_f64_u(");
			}
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 1);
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i32(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = ");
			append_reg(line, a.reg);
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
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i64_to_f64_s(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i64_to_f64_u(");
			}
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 1);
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32_to_bits(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::i32, d);
			return;
		}
		case 0xBD: // i64.reinterpret_f64
		{
			stack_val a;
			pop_expect(valtype::f64, off, a);
			u32 const d{alloc_regs(2)};
			str l1;
			append_reg(l1, d);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ", ");
			append_reg(l1, d + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, " = W_f64_to_bits(");
			append_reg(l1, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(l1)}, ")");
			emit_line(l1);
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f32_from_bits(");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_f64_from_bits(");
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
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
			u32 const dlo{alloc_regs(2)};
			u32 const dhi{alloc_regs(2)};
			str line;
			auto append_lhs{[&](u32 const reg, bool &f) {
				if (!f)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				}
				f = false;
				append_reg(line, reg);
			}};
			bool first{true};
			append_lhs(dlo, first);
			append_lhs(dlo + 1, first);
			append_lhs(dhi, first);
			append_lhs(dhi + 1, first);
			if (ins.op == 0xFC13)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i64_add128(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i64_sub128(");
			}
			bool first_arg{true};
			auto append_arg{[&](u32 const reg) {
				if (!first_arg)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				}
				first_arg = false;
				append_reg(line, reg);
			}};
			append_arg(alo.reg);
			append_arg(alo.reg + 1);
			append_arg(ahi.reg);
			append_arg(ahi.reg + 1);
			append_arg(blo.reg);
			append_arg(blo.reg + 1);
			append_arg(bhi.reg);
			append_arg(bhi.reg + 1);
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
			u32 const dlo{alloc_regs(2)};
			u32 const dhi{alloc_regs(2)};
			str line;
			bool first{true};
			auto append_lhs{[&](u32 const reg) {
				if (!first)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
				}
				first = false;
				append_reg(line, reg);
			}};
			append_lhs(dlo);
			append_lhs(dlo + 1);
			append_lhs(dhi);
			append_lhs(dhi + 1);
			if (ins.op == 0xFC15)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i64_mul_wide_s(");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, " = W_i64_mul_wide_u(");
			}
			append_reg(line, a.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, a.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ", ");
			append_reg(line, b.reg + 1);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(line)}, ")");
			emit_line(line);
			push_val(valtype::i64, dlo);
			push_val(valtype::i64, dhi);
			return;
		}
		case 0xFC20:
		case 0xFC21:
		case 0xFC22:
		case 0xFC23:
		case 0xFC24:
		case 0xFC25:
		case 0xFC26:
		case 0xFC27:
		case 0xFC28:
		case 0xFC29:
		case 0xFC2A:
		case 0xFC2B:
		case 0xFC2C:
		case 0xFC2D:
		case 0xFC2E:
		case 0xFC2F:
		case 0xFC33:
		case 0xFC36:
		case 0xFC37:
		case 0xFC38:
			handle_memtag(ins);
			return;
		default:
			fail(::fast_io::concat_fast_io("unsupported instruction opcode 0x", static_cast<u32>(ins.op)), off);
		}
	}

	wasm_module const &mod_;
	u32 func_index_;
	sz file_size_;
	vec<u32> const &canon_;
	vec<u32> const &global_bases_;
	u32 param_regs_{};
	bool memtag_{};
	bool no_bounds_check_{};
	func_body const *body_{};
	functype ft_{};
	vec<valtype> locals_;
	vec<u32> local_bases_;
	vec<u8> direct_local_alias_;
	vec<lua_block> blocks_;
	vec<ctrl_frame> ctrl_;
	vec<stack_val> stack_;
	i32 cur_{};
	u32 next_vreg_{};
	vec<u8> free_regs_;
	vec<u8> pending_free_;
	vec<u32> pending_list_;
	struct reg_alloc
	{
		u32 base{};
		u32 count{};
	};
	vec<reg_alloc> scratch_allocs_;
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

void emit_const_expr(str &out, wasm_module const &mod, vec<u32> const &global_bases, const_expr const &e,
					 u32 lane = 0)
{
	(void)mod;
	if (e.is_global_get)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 "__G[", global_bases[e.global_index] + lane, "]");
		return;
	}
	switch (e.type)
	{
	case valtype::i32:
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, static_cast<u32>(e.bits));
		break;
	case valtype::i64:
	{
		u32 const lo{static_cast<u32>(e.bits & 0xFFFFFFFFull)};
		u32 const hi{static_cast<u32>((e.bits >> 32) & 0xFFFFFFFFull)};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, lane == 0 ? lo : hi);
		break;
	}
	case valtype::f32:
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "W_f32_from_bits(", static_cast<u32>(e.bits), ")");
		break;
	case valtype::f64:
	{
		u32 const lo{static_cast<u32>(e.bits & 0xFFFFFFFFull)};
		u32 const hi{static_cast<u32>((e.bits >> 32) & 0xFFFFFFFFull)};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, "W_f64_from_bits(", lo, ", ", hi, ")");
		break;
	}
	case valtype::v128:
		break;
	}
}

u32 canonical_type(wasm_module const &mod, vec<u32> const &canon, u32 type_index)
{
	(void)mod;
	return canon[type_index];
}


bool lua_ident_start(char c) noexcept
{
	return c == '_' || ::fast_io::char_category::is_c_alpha(c);
}

bool lua_ident_char(char c) noexcept
{
	return c == '_' || ::fast_io::char_category::is_c_alnum(c);
}

bool lua_space(char c) noexcept
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

constexpr sz lua_npos{static_cast<sz>(-1)};

sz find_substring(::fast_io::string_view hay, ::fast_io::string_view needle, sz start = 0) noexcept
{
	if (needle.is_empty())
	{
		return start <= hay.size() ? start : lua_npos;
	}
	if (hay.size() < needle.size() || start > hay.size() - needle.size())
	{
		return lua_npos;
	}
	sz const limit{hay.size() - needle.size() + 1};
	for (sz i{start}; i != limit; ++i)
	{
		bool same{true};
		for (sz j{}, n{needle.size()}; j != n; ++j)
		{
			if (hay[i + j] != needle[j])
			{
				same = false;
				break;
			}
		}
		if (same)
		{
			return i;
		}
	}
	return lua_npos;
}

bool lua_needs_sep(char a, char b) noexcept
{
	if (lua_ident_char(a) && lua_ident_char(b))
	{
		return true;
	}
	if ((a == '"' || a == '\'') && (lua_ident_char(b) || b == '"' || b == '\''))
	{
		return true;
	}
	if ((b == '"' || b == '\'') && (lua_ident_char(a) || a == '"' || a == '\''))
	{
		return true;
	}
	if (::fast_io::char_category::is_c_digit(a) && b == '.')
	{
		return true;
	}
	if ((a == '-' && b == '-') || (a == '.' && b == '.') || (a == '=' && b == '=') ||
		(a == '~' && b == '=') || (a == '<' && b == '=') || (a == '>' && b == '=') ||
		(a == '/' && b == '/'))
	{
		return true;
	}
	if ((a == '[' && (b == '[' || b == '=')) || (a == ']' && b == ']'))
	{
		return true;
	}
	return false;
}

str minify_lua(::fast_io::string_view src) throws
{
	str out;
	out.reserve(src.size());
	bool have_prev{};
	bool pending{};
	char prev{};
	sz i{}, n{src.size()};
	while (i != n)
	{
		char const c{src[i]};
		if (lua_space(c))
		{
			pending = true;
			++i;
			continue;
		}
		if (c == '-' && i + 1 < n && src[i + 1] == '-')
		{
			i += 2;
			if (i < n && src[i] == '[')
			{
				sz j{i + 1};
				while (j < n && src[j] == '=')
				{
					++j;
				}
				if (j < n && src[j] == '[')
				{
					sz const eq{j - i - 1};
					sz k{j + 1};
					while (k < n)
					{
						if (src[k] == ']')
						{
							sz m{k + 1};
							sz e{};
							while (e != eq && m < n && src[m] == '=')
							{
								++m;
								++e;
							}
							if (e == eq && m < n && src[m] == ']')
							{
								k = m + 1;
								break;
							}
						}
						++k;
					}
					i = k;
					pending = true;
					continue;
				}
			}
			while (i < n && src[i] != '\n')
			{
				++i;
			}
			pending = true;
			continue;
		}
		if (c == '"' || c == '\'')
		{
			if (have_prev && pending && lua_needs_sep(prev, c))
			{
				out.push_back(' ');
			}
			out.push_back(c);
			++i;
			while (i < n)
			{
				char const sc{src[i]};
				out.push_back(sc);
				++i;
				if (sc == '\\' && i < n)
				{
					out.push_back(src[i]);
					++i;
				}
				else if (sc == c)
				{
					break;
				}
			}
			prev = c;
			have_prev = true;
			pending = false;
			continue;
		}
		if (c == '[')
		{
			sz j{i + 1};
			while (j < n && src[j] == '=')
			{
				++j;
			}
			if (j < n && src[j] == '[')
			{
				sz const eq{j - i - 1};
				sz end_idx{n};
				for (sz k{j + 1}; k < n; ++k)
				{
					if (src[k] != ']')
					{
						continue;
					}
					sz m{k + 1};
					sz e{};
					while (e != eq && m < n && src[m] == '=')
					{
						++m;
						++e;
					}
					if (e == eq && m < n && src[m] == ']')
					{
						end_idx = m + 1;
						break;
					}
				}
				if (have_prev && pending && lua_needs_sep(prev, c))
				{
					out.push_back(' ');
				}
				out.append(src.subview_unchecked(i, end_idx - i));
				prev = src[end_idx - 1];
				have_prev = true;
				pending = false;
				i = end_idx;
				continue;
			}
		}
		if (have_prev && pending && lua_needs_sep(prev, c))
		{
			out.push_back(' ');
		}
		out.push_back(c);
		prev = c;
		have_prev = true;
		pending = false;
		++i;
	}
	return out;
}

vec<::fast_io::string_view> collect_used_w_methods(str const &body)
{
	vec<::fast_io::string_view> methods;
	sz const n{body.size()};
	for (sz i{}, end{n}; i != end; ++i)
	{
		if (body[i] != 'W' || i + 2 >= end || body[i + 1] != '_')
		{
			continue;
		}
		if (i != 0 && lua_ident_char(body[i - 1]))
		{
			continue;
		}
		sz j{i + 2};
		if (!lua_ident_start(body[j]))
		{
			continue;
		}
		++j;
		while (j < end && lua_ident_char(body[j]))
		{
			++j;
		}
		::fast_io::string_view const method{body.subview_unchecked(i + 2, j - (i + 2))};
		bool seen{false};
		for (::fast_io::string_view const &m : methods)
		{
			if (m == method)
			{
				seen = true;
				break;
			}
		}
		if (!seen)
		{
			methods.push_back(method);
		}
		i = j - 1;
	}
	return methods;
}

str build_aliased_body(str const &body, vec<::fast_io::string_view> const &methods) throws
{
	static constexpr ::fast_io::string_view marker{"\tlocal F = {}\n"};
	::fast_io::string_view const body_view{body.subview(0)};
	sz const marker_pos{find_substring(body_view, marker, 0)};
	if (marker_pos == lua_npos || methods.is_empty())
	{
		::fast_io::string_view const view{body.subview(0)};
		str copy;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(copy)}, view);
		return copy;
	}
	str out;
	::fast_io::ostring_ref_fast_io writer{__builtin_addressof(out)};
	::fast_io::io::print(writer, body_view.subview_unchecked(0, marker_pos), "\tlocal ");
	bool first{true};
	for (::fast_io::string_view const &m : methods)
	{
		if (!first)
		{
			::fast_io::io::print(writer, ", ");
		}
		first = false;
		::fast_io::io::print(writer, "W_", m);
	}
	::fast_io::io::print(writer, " = ");
	first = true;
	for (::fast_io::string_view const &m : methods)
	{
		if (!first)
		{
			::fast_io::io::print(writer, ", ");
		}
		first = false;
		::fast_io::io::print(writer, "W", ".", m);
	}
	::fast_io::io::print(writer, "\n", body_view.subview_unchecked(marker_pos));
	return out;
}

struct runtime_item
{
	::fast_io::string_view text;
	::fast_io::string_view export_name;
	vec<::fast_io::string_view> defs;
	vec<sz> deps;
	bool always_keep{};
};

void parse_runtime_items(::fast_io::string_view rt, sz body_start, sz body_end, vec<runtime_item> &items)
{
	sz pos{body_start};
	while (pos < body_end)
	{
		sz line_end{pos};
		while (line_end < body_end && rt[line_end] != '\n')
		{
			++line_end;
		}
		sz const next{line_end < body_end ? line_end + 1 : body_end};
		if (line_end == pos)
		{
			pos = next;
			continue;
		}
		::fast_io::string_view const line{rt.subview_unchecked(pos, line_end - pos)};
		if (line.starts_with("local function "))
		{
			sz name_end{15};
			while (name_end < line.size() && line[name_end] != '(')
			{
				++name_end;
			}
			runtime_item it{};
			it.defs.push_back(rt.subview_unchecked(pos + 15, name_end - 15));
			sz item_end{next};
			if (!line.ends_with(" end"))
			{
				sz scan{next};
				item_end = body_end;
				while (scan < body_end)
				{
					sz le{scan};
					while (le < body_end && rt[le] != '\n')
					{
						++le;
					}
					sz const nx{le < body_end ? le + 1 : body_end};
					if (le - scan == 3 && rt[scan] == 'e' && rt[scan + 1] == 'n' && rt[scan + 2] == 'd')
					{
						item_end = nx;
						break;
					}
					scan = nx;
				}
			}
			it.text = rt.subview_unchecked(pos, item_end - pos);
			items.push_back(it);
			pos = item_end;
		}
		else if (line.starts_with("local __and4"))
		{
			sz scan{next};
			sz item_end{body_end};
			while (scan < body_end)
			{
				sz le{scan};
				while (le < body_end && rt[le] != '\n')
				{
					++le;
				}
				sz const nx{le < body_end ? le + 1 : body_end};
				if (le - scan == 3 && rt[scan] == 'e' && rt[scan + 1] == 'n' && rt[scan + 2] == 'd')
				{
					item_end = nx;
					break;
				}
				scan = nx;
			}
			runtime_item it{};
			it.text = rt.subview_unchecked(pos, item_end - pos);
			it.defs.push_back("__and4");
			it.defs.push_back("__or4");
			it.defs.push_back("__xor4");
			items.push_back(it);
			pos = item_end;
		}
		else if (line.starts_with("W_") || line.starts_with("W.") || line.size() > 2)
		{
			sz eq{};
			while (eq < line.size() && line[eq] != '=')
			{
				++eq;
			}
			sz name_start{2};
			while (name_start < eq && (line[name_start] == ' ' || line[name_start] == '\t'))
			{
				++name_start;
			}
			sz name_end{eq};
			while (name_end > name_start && (line[name_end - 1] == ' ' || line[name_end - 1] == '\t'))
			{
				--name_end;
			}
			runtime_item it{};
			it.export_name = rt.subview_unchecked(pos + name_start, name_end - name_start);
			it.text = rt.subview_unchecked(pos, next - pos);
			items.push_back(it);
			pos = next;
		}
		else
		{
			runtime_item it{};
			it.text = rt.subview_unchecked(pos, next - pos);
			it.always_keep = true;
			items.push_back(it);
			pos = next;
		}
	}
}

void runtime_compute_deps(vec<runtime_item> &items)
{
	for (sz idx{}, n{items.size()}; idx != n; ++idx)
	{
		::fast_io::string_view const text{items[idx].text};
		sz i{}, tn{text.size()};
		while (i != tn)
		{
			char const c{text[i]};
			if (c == '"' || c == '\'')
			{
				char const q{c};
				++i;
				while (i != tn)
				{
					char const sc{text[i]};
					++i;
					if (sc == '\\' && i != tn)
					{
						++i;
					}
					else if (sc == q)
					{
						break;
					}
				}
				continue;
			}
			if (c == '-' && i + 1 < tn && text[i + 1] == '-')
			{
				i += 2;
				while (i != tn && text[i] != '\n')
				{
					++i;
				}
				continue;
			}
			if (!lua_ident_start(c))
			{
				++i;
				continue;
			}
			sz const start{i};
			++i;
			while (i != tn && lua_ident_char(text[i]))
			{
				++i;
			}
			::fast_io::string_view const tok{text.subview_unchecked(start, i - start)};
			for (sz di{}, dn{items.size()}; di != dn; ++di)
			{
				if (di == idx)
				{
					continue;
				}
				bool match{};
				for (::fast_io::string_view const &def : items[di].defs)
				{
					if (def == tok)
					{
						match = true;
						break;
					}
				}
				if (!match)
				{
					continue;
				}
				bool exists{};
				for (sz const dep : items[idx].deps)
				{
					if (dep == di)
					{
						exists = true;
						break;
					}
				}
				if (!exists)
				{
					items[idx].deps.push_back(di);
				}
			}
		}
	}
}

void mark_runtime_root(vec<runtime_item> const &items, vec<bool> &needed, vec<sz> &work,
					   ::fast_io::string_view method)
{
	for (sz i{}, n{items.size()}; i != n; ++i)
	{
		if (!items[i].export_name.is_empty() && items[i].export_name == method)
		{
			if (!needed[i])
			{
				needed[i] = true;
				work.push_back(i);
			}
		}
	}
}

str slice_runtime(vec<::fast_io::string_view> const &used_methods, bool root_new_memory,
				  bool root_new_table, bool memtag, bool no_bounds_check) throws
{
	::fast_io::string_view const rt{wow_lua_runtime, sizeof(wow_lua_runtime) - 1};
	sz const header_end{find_substring(rt, "local function __trap", 0)};
	if (header_end == lua_npos)
	{
		str fallback;
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(fallback)}, rt);
		return fallback;
	}
	sz const tail_pos{find_substring(rt, "return W", header_end)};
	sz const body_end{tail_pos == lua_npos ? rt.size() : tail_pos};
	vec<runtime_item> items;
	parse_runtime_items(rt, header_end, body_end, items);
	runtime_compute_deps(items);
	vec<bool> needed(items.size());
	vec<sz> work;
	for (sz i{}, n{items.size()}; i != n; ++i)
	{
		if (items[i].always_keep)
		{
			needed[i] = true;
			work.push_back(i);
		}
	}
	for (::fast_io::string_view const &m : used_methods)
	{
		mark_runtime_root(items, needed, work, m);
	}
	if (root_new_memory)
	{
		mark_runtime_root(items, needed, work, "new_memory");
	}
	if (root_new_table)
	{
		mark_runtime_root(items, needed, work, "new_table");
	}
	if (memtag)
	{
		mark_runtime_root(items, needed, work, "mem_read8_tagged");
		mark_runtime_root(items, needed, work, "mem_read16_tagged");
		mark_runtime_root(items, needed, work, "mem_read32_tagged");
		mark_runtime_root(items, needed, work, "mem_write8_tagged");
		mark_runtime_root(items, needed, work, "mem_write16_tagged");
		mark_runtime_root(items, needed, work, "mem_write32_tagged");
	}
	if (no_bounds_check)
	{
		mark_runtime_root(items, needed, work, "mem_read8_unchecked");
		mark_runtime_root(items, needed, work, "mem_read16_unchecked");
		mark_runtime_root(items, needed, work, "mem_read32_unchecked");
		mark_runtime_root(items, needed, work, "mem_write8_unchecked");
		mark_runtime_root(items, needed, work, "mem_write16_unchecked");
		mark_runtime_root(items, needed, work, "mem_write32_unchecked");
	}
	while (!work.is_empty())
	{
		sz const idx{work.back()};
		work.pop_back();
		for (sz const dep : items[idx].deps)
		{
			if (!needed[dep])
			{
				needed[dep] = true;
				work.push_back(dep);
			}
		}
	}
	str out;
	::fast_io::ostring_ref_fast_io writer{__builtin_addressof(out)};
	::fast_io::io::print(writer, rt.subview_unchecked(0, header_end));
	for (sz i{}, n{items.size()}; i != n; ++i)
	{
		if (needed[i])
		{
			::fast_io::io::print(writer, items[i].text);
		}
	}
	::fast_io::io::print(writer, rt.subview_unchecked(tail_pos == lua_npos ? rt.size() : tail_pos));
	return out;
}
} // namespace

str emit_lua(wasm_module const &mod, str const &filename, emit_options const &opts) throws
{
	(void)filename;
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

	vec<u32> global_bases(mod.globals.size());
	u32 global_slots{};
	for (sz i{}, n{mod.globals.size()}; i != n; ++i)
	{
		global_bases[i] = global_slots;
		valtype const t{mod.globals[i].type};
		global_slots += t == valtype::i64 ? 2u : (t == valtype::v128 ? 4u : 1u);
	}

	// Lower all functions first.
	u32 const imported{mod.imported_func_count};
	u32 const total_funcs{static_cast<u32>(mod.func_type_indices.size())};
	vec<str> lowered_funcs(total_funcs);
	for (u32 fi{imported}, n{total_funcs}; fi != n; ++fi)
	{
		function_lowerer lower{mod, fi, 0, canon, global_bases, opts.memtag, opts.no_bounds_check};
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
	str body;
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tlocal F = {}\n", "\tlocal __G = {}\n", "\tlocal __T = {}\n", "\tlocal __M = nil\n", "\tlocal E = {}\n", "\tlocal __FT = {}\n");
	if (opts.memtag)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)},
							 "\tlocal __memtag_random = nil\n"
							 "\tif __imports[\"wowcc\"] ~= nil then __memtag_random = __imports[\"wowcc\"][\"memtag_random\"] end\n"
							 "\tif type(__memtag_random) ~= \"function\" then error(\"missing import wowcc.memtag_random\", 0) end\n");
	}
	if (has_data_ops)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tlocal __DATA = {}\n");
		for (sz i{}, n{mod.data.size()}; i != n; ++i)
		{
			data_segment const &seg{mod.data[i]};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t__DATA[", static_cast<u32>(i), "] = ");
			append_bytes_literal(body, seg.bytes, 0, seg.bytes.size());
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\n");
		}
	}
	// Function type map (canonical ids).
	for (u32 fi{}, n{total_funcs}; fi != n; ++fi)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t__FT[", fi, "] = ", canonical_type(mod, canon, mod.func_type_indices[fi]), "\n");
	}
	// Resolve imports.
	u32 imp_func_i{};
	u32 imp_table_i{};
	u32 imp_glob_i{};
	for (sz i{}, n{mod.imports.size()}; i != n; ++i)
	{
		import_entry const &e{mod.imports[i]};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tdo\n\t\tlocal __imp = __imports[");
		append_string_literal(body, e.module_name);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "]\n\t\tif __imp == nil then error(\"missing import module\", 0) end\n\t\t__imp = __imp[");
		append_string_literal(body, e.field_name);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "]\n");
		switch (e.kind)
		{
		case import_kind::func:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\tif type(__imp) ~= \"function\" then error(\"imported function is not callable\", 0) end\n\t\tF[", imp_func_i, "] = __imp\n");
			++imp_func_i;
			break;
		case import_kind::memory:
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\tif type(__imp) ~= \"table\" then error(\"imported memory is not an object\", 0) end\n\t\t__M = __imp\n");
			break;
		}
		case import_kind::table:
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\tif type(__imp) ~= \"table\" then error(\"imported table is not an object\", 0) end\n\t\t__T[", imp_table_i, "] = __imp\n");
			++imp_table_i;
			break;
		}
		case import_kind::global:
		{
			u32 const count{e.global_type == valtype::i64 ? 2u : (e.global_type == valtype::v128 ? 4u : 1u)};
			u32 const base{global_bases[imp_glob_i]};
			if (count == 1)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\tif type(__imp) == \"table\" then __imp = __imp.value end\n\t\t__G[", base, "] = __imp\n");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)},
									 "\t\tif type(__imp) == \"table\" and __imp.value ~= nil then __imp = __imp.value end\n"
									 "\t\tif type(__imp) ~= \"table\" then error(\"multi-register imported global must be a table\", 0) end\n");
				for (u32 k{}; k != count; ++k)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)},
										 "\t\t__G[", base + k, "] = __imp[", k + 1, "]\n");
				}
			}
			++imp_glob_i;
			break;
		}
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tend\n");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t__M = W_new_memory(", m.lim.min, ", ", m.lim.has_max ? m.lim.max : 65536u, ")\n");
		}
		if (opts.memtag && !mod.memories.is_empty())
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)},
								 "\t__M.tagging = true\n"
								 "\tif __M.tags == nil then __M.tags = {}; __M.tags[0] = 7 end\n");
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
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t__T[", i, "] = W_new_table(", t.lim.min, ", ", t.lim.has_max ? t.lim.max : t.lim.min, ")\n");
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
		u32 const count{g.type == valtype::i64 ? 2u : (g.type == valtype::v128 ? 4u : 1u)};
		for (u32 k{}; k != count; ++k)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t__G[", global_bases[i] + k, "] = ");
			emit_const_expr(body, mod, global_bases, g.init, k);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\n");
		}
	}
	// Define functions.
	for (u32 fi{imported}, n{total_funcs}; fi != n; ++fi)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, lowered_funcs[fi]);
	}
	// Initialize element segments.
	for (sz i{}, n{mod.elems.size()}; i != n; ++i)
	{
		elem_segment const &seg{mod.elems[i]};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tdo\n\t\tlocal __off = W_u32(");
		emit_const_expr(body, mod, global_bases, seg.offset);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, ")\n\t\tlocal __tab = __T[", seg.table_index, "]\n\t\tif __off + ", static_cast<u32>(seg.func_indices.size()), " > __tab.size then W_trap(\"out of bounds table access\") end\n");
		for (sz j{}, m{seg.func_indices.size()}; j != m; ++j)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\t__tab.cells[__off + ", static_cast<u32>(j), "] = ", seg.func_indices[j], "\n");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tend\n");
	}
	// Initialize data segments.
	for (sz i{}, n{mod.data.size()}; i != n; ++i)
	{
		data_segment const &seg{mod.data[i]};
		if (seg.passive)
		{
			continue;
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tdo\n\t\tlocal __off = W_u32(");
		emit_const_expr(body, mod, global_bases, seg.offset);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, ")\n");
		sz const chunk{2048};
		sz const total{seg.bytes.size()};
		sz const chunk_count{(total + chunk - 1) / chunk};
		for (sz ci{}; ci != chunk_count; ++ci)
		{
			sz const p{ci * chunk};
			sz const len{(total - p < chunk) ? (total - p) : chunk};
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\tW_mem_init(__M, __off + ", static_cast<u32>(p), ", ");
			append_bytes_literal(body, seg.bytes, p, len);
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, ")\n");
		}
		if (has_data_ops)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\t\t__DATA[", static_cast<u32>(i), "] = nil\n");
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tend\n");
	}
	if (opts.memtag && !mod.memtag_globals.is_empty())
	{
		for (memtag_global_range const &range : mod.memtag_globals)
		{
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)},
								 "\tdo\n\t\tlocal __tag = W_u32(__memtag_random()) % 16\n"
								 "\t\tif __tag == 0 then __tag = 7 end\n"
								 "\t\tW_memtag_store_range(__M, ",
								 range.address, ", ", range.size, ", __tag)\n\tend\n");
		}
	}
	// Exports.
	for (sz i{}, n{mod.exports.size()}; i != n; ++i)
	{
		export_entry const &e{mod.exports[i]};
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tE[");
		append_string_literal(body, e.name);
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "] = ");
		switch (e.kind)
		{
		case export_kind::func:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "F[", e.index, "]");
			break;
		case export_kind::memory:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "__M");
			break;
		case export_kind::table:
			::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "__T[", e.index, "]");
			break;
		case export_kind::global:
		{
			global_desc const &g{mod.globals[e.index]};
			u32 const count{g.type == valtype::i64 ? 2u : (g.type == valtype::v128 ? 4u : 1u)};
			u32 const base{global_bases[e.index]};
			if (count == 1)
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "setmetatable({}, { __index = function() return __G[", base, "] end, __newindex = function(_, v) ");
				if (g.mut)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "__G[", base, "] = v");
				}
				else
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "error(\"immutable global\", 0)");
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, " end })");
			}
			else
			{
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "setmetatable({}, { __index = function() local t = {} ");
				for (u32 k{}; k != count; ++k)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "t[", k + 1, "] = __G[", base + k, "]; ");
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "return t end, __newindex = function(_, v) ");
				if (g.mut)
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "for k = 1, ", count, " do __G[", base, " + k - 1] = v[k] end");
				}
				else
				{
					::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "error(\"immutable global\", 0)");
				}
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, " end })");
			}
			break;
		}
		}
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\n");
	}
	// Start function.
	if (mod.has_start)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\tF[", mod.start_index, "]()\n");
	}
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(body)}, "\treturn { exports = E }\n");

	vec<::fast_io::string_view> const used_methods{collect_used_w_methods(body)};
	str aliased_body{build_aliased_body(body, used_methods)};
	str runtime_text;
	if (opts.strip)
	{
		runtime_text = slice_runtime(used_methods, mod.imported_memory_count != 0, mod.imported_table_count != 0, opts.memtag, opts.no_bounds_check);
	}
	else
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(runtime_text)},
							 ::fast_io::string_view{wow_lua_runtime});
	}
	str out;
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
						 "-- generated by wowcc-wasm2lua (target vanillalua-wow)\n");
	if (!opts.wow_namespace.is_empty())
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 "local addon_name, ns = ...\n");
		::fast_io::string_view const ns_path{opts.wow_namespace.c_str(), opts.wow_namespace.size()};
		for (sz i{}, n{ns_path.size()}; i != n; ++i)
		{
			if (ns_path[i] == '.')
			{
				::fast_io::string_view const prefix{ns_path.subview(0, i)};
				::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
									 "ns.", prefix, " = ns.", prefix, " or {}\n");
			}
		}
	}
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
						 runtime_text);
	if (opts.no_bounds_check)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 "W.mem_read8 = W.mem_read8_unchecked\n"
							 "W.mem_read16 = W.mem_read16_unchecked\n"
							 "W.mem_read32 = W.mem_read32_unchecked\n"
							 "W.mem_write8 = W.mem_write8_unchecked\n"
							 "W.mem_write16 = W.mem_write16_unchecked\n"
							 "W.mem_write32 = W.mem_write32_unchecked\n");
	}
	if (opts.memtag)
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 "W.mem_read8 = W.mem_read8_tagged\n"
							 "W.mem_read16 = W.mem_read16_tagged\n"
							 "W.mem_read32 = W.mem_read32_tagged\n"
							 "W.mem_write8 = W.mem_write8_tagged\n"
							 "W.mem_write16 = W.mem_write16_tagged\n"
							 "W.mem_write32 = W.mem_write32_tagged\n");
	}
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
						 "\nlocal function __w2l_instantiate(__imports)\n",
						 "\t__imports = __imports or {}\n", aliased_body, "end\n\n");
	if (!opts.wow_namespace.is_empty())
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 "ns.", ::fast_io::string_view{opts.wow_namespace.c_str(), opts.wow_namespace.size()},
							 " = { instantiate = __w2l_instantiate");
	}
	else
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 "return { instantiate = __w2l_instantiate");
	}
	if (!opts.strip || !mod.memories.is_empty())
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 ", new_memory = W.new_memory");
	}
	if (!opts.strip || !mod.tables.is_empty())
	{
		::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)},
							 ", new_table = W.new_table");
	}
	::fast_io::io::print(::fast_io::ostring_ref_fast_io{__builtin_addressof(out)}, " }\n");
	if (opts.strip)
	{
		return minify_lua(out.subview(0));
	}
	return out;
}

} // namespace wowcc::wasm2lua

#include <cstddef>
#include <cstdint>

#include <fast_io_dsal/deque.h>
#include <fast_io_dsal/vector.h>

namespace
{

using vec_type = ::fast_io::vector<::std::size_t>;
alignas(vec_type) unsigned char vec_storage[sizeof(vec_type)];
vec_type *vec_ptr{};
using deq_type = ::fast_io::deque<::std::size_t>;
alignas(deq_type) unsigned char deq_storage[sizeof(deq_type)];
deq_type *deq_ptr{};

} // namespace

extern "C"
{

__attribute__((export_name("arith_loop")))
::std::int_least32_t arith_loop(::std::size_t n, ::std::uint_least32_t seed)
{
	::std::uint_least32_t x = seed;
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		x = x * 1664525u + 1013904223u;
		x ^= x >> 7;
	}
	return static_cast<::std::int_least32_t>(x);
}

__attribute__((export_name("fill_points")))
::std::size_t fill_points(::std::size_t addr, ::std::size_t n)
{
	::std::int_least32_t *p = reinterpret_cast<::std::int_least32_t *>(addr);
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		p[i] = static_cast<::std::int_least32_t>((i * 37 + 11) % 1024);
	}
	return n;
}

__attribute__((export_name("inner_product")))
::std::int_least32_t inner_product(::std::size_t addr, ::std::size_t n)
{
	::std::int_least32_t const *p = reinterpret_cast<::std::int_least32_t const *>(addr);
	::std::uint_least32_t s{};
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		s += static_cast<::std::uint_least32_t>(p[i]);
	}
	return static_cast<::std::int_least32_t>(s);
}

__attribute__((export_name("vec_reset")))
::std::int_least32_t vec_reset()
{
	if (vec_ptr != nullptr)
	{
		vec_ptr->~vec_type();
		vec_ptr = nullptr;
	}
	vec_ptr = new (static_cast<void *>(vec_storage)) vec_type();
	return 0;
}

__attribute__((export_name("vec_reserve")))
::std::size_t vec_reserve(::std::size_t n)
{
	vec_ptr->reserve(n);
	return vec_ptr->capacity();
}

__attribute__((export_name("vec_push")))
::std::int_least32_t vec_push(::std::size_t n)
{
	::std::size_t sum{};
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		::std::size_t const v{i * 3 + 1};
		vec_ptr->push_back(v);
		sum += v;
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("vec_push_unchecked")))
::std::int_least32_t vec_push_unchecked(::std::size_t n)
{
	::std::size_t sum{};
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		::std::size_t const v{i * 3 + 1};
		vec_ptr->push_back_unchecked(v);
		sum += v;
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("vec_sum")))
::std::int_least32_t vec_sum()
{
	::std::size_t sum{};
	for (auto const e : *vec_ptr)
	{
		sum += e;
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("vec_scope_build")))
::std::int_least32_t vec_scope_build(::std::size_t n)
{
	::std::size_t sum{};
	{
		vec_type vec;
		for (::std::size_t i{}, count{n}; i != count; ++i)
		{
			::std::size_t const v{i * 3 + 1};
			vec.push_back(v);
			sum += v;
		}
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("vec_scope_reserved")))
::std::int_least32_t vec_scope_reserved(::std::size_t n)
{
	::std::size_t sum{};
	{
		vec_type vec;
		vec.reserve(n);
		for (::std::size_t i{}, count{n}; i != count; ++i)
		{
			::std::size_t const v{i * 3 + 1};
			vec.push_back_unchecked(v);
			sum += v;
		}
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("deque_reset")))
::std::int_least32_t deque_reset()
{
	if (deq_ptr != nullptr)
	{
		deq_ptr->~deq_type();
		deq_ptr = nullptr;
	}
	deq_ptr = new (static_cast<void *>(deq_storage)) deq_type();
	return 0;
}

__attribute__((export_name("deque_push_values")))
::std::size_t deque_push_values(::std::size_t n)
{
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		deq_ptr->push_back(i);
	}
	return n;
}

__attribute__((export_name("deque_sum_values")))
::std::int_least32_t deque_sum_values()
{
	::std::size_t sum{};
	for (auto const e : *deq_ptr)
	{
		sum += e;
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("deque_scope")))
::std::int_least32_t deque_scope(::std::size_t n)
{
	::std::size_t sum{};
	{
		::fast_io::deque<::std::size_t> dq;
		for (::std::size_t i{}, count{n}; i != count; ++i)
		{
			::std::size_t const v{i * 3 + 1};
			dq.push_back(v);
			sum += v;
		}
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("wasm_churn")))
::std::int_least32_t wasm_churn(::std::size_t n)
{
	::std::uint_least32_t sum{};
	struct rec
	{
		::std::uint_least32_t a;
		::std::uint_least32_t b;
		::std::uint_least32_t c;
	};
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		rec r{};
		r.a = static_cast<::std::uint_least32_t>(i);
		r.b = static_cast<::std::uint_least32_t>(i + i);
		r.c = static_cast<::std::uint_least32_t>((i * 3) % 1024);
		sum += r.a + r.b + r.c;
	}
	return static_cast<::std::int_least32_t>(sum);
}

}

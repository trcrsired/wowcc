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
int arith_loop(int n, int seed)
{
	unsigned x = static_cast<unsigned>(seed);
	for (int i = 0; i < n; ++i)
	{
		x = x * 1664525u + 1013904223u;
		x ^= x >> 7;
	}
	return static_cast<int>(x);
}

__attribute__((export_name("fill_points")))
int fill_points(int addr, int n)
{
	int *p = reinterpret_cast<int *>(static_cast<unsigned long>(addr));
	for (int i = 0; i < n; ++i)
	{
		p[i] = (i * 37 + 11) % 1024;
	}
	return n;
}

__attribute__((export_name("inner_product")))
int inner_product(int addr, int n)
{
	int const *p = reinterpret_cast<int const *>(static_cast<unsigned long>(addr));
	int s = 0;
	for (int i = 0; i < n; ++i)
	{
		s += p[i];
	}
	return s;
}

__attribute__((export_name("vec_reset")))
int vec_reset()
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
int vec_reserve(int n)
{
	vec_ptr->reserve(static_cast<::std::size_t>(n));
	return static_cast<int>(vec_ptr->capacity());
}

__attribute__((export_name("vec_push")))
int vec_push(int n)
{
	int sum{};
	for (int i = 0; i < n; ++i)
	{
		::std::size_t const v{static_cast<::std::size_t>(i * 3 + 1)};
		vec_ptr->push_back(v);
		sum += static_cast<int>(v);
	}
	return sum;
}

__attribute__((export_name("vec_push_unchecked")))
int vec_push_unchecked(int n)
{
	int sum{};
	for (int i = 0; i < n; ++i)
	{
		::std::size_t const v{static_cast<::std::size_t>(i * 3 + 1)};
		vec_ptr->push_back_unchecked(v);
		sum += static_cast<int>(v);
	}
	return sum;
}

__attribute__((export_name("vec_sum")))
int vec_sum()
{
	int sum{};
	for (auto const e : *vec_ptr)
	{
		sum += static_cast<int>(e);
	}
	return sum;
}

__attribute__((export_name("vec_scope_build")))
int vec_scope_build(int n)
{
	int sum{};
	{
		vec_type vec;
		for (int i = 0; i < n; ++i)
		{
			::std::size_t const v{static_cast<::std::size_t>(i * 3 + 1)};
			vec.push_back(v);
			sum += static_cast<int>(v);
		}
	}
	return sum;
}

__attribute__((export_name("vec_scope_reserved")))
int vec_scope_reserved(int n)
{
	int sum{};
	{
		vec_type vec;
		vec.reserve(static_cast<::std::size_t>(n));
		for (int i = 0; i < n; ++i)
		{
			::std::size_t const v{static_cast<::std::size_t>(i * 3 + 1)};
			vec.push_back_unchecked(v);
			sum += static_cast<int>(v);
		}
	}
	return sum;
}

__attribute__((export_name("deque_reset")))
int deque_reset()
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
int deque_push_values(int n)
{
	for (int i = 0; i < n; ++i)
	{
		deq_ptr->push_back(static_cast<::std::size_t>(i));
	}
	return n;
}

__attribute__((export_name("deque_sum_values")))
int deque_sum_values()
{
	int sum{};
	for (auto const e : *deq_ptr)
	{
		sum += static_cast<int>(e);
	}
	return sum;
}

__attribute__((export_name("deque_scope")))
int deque_scope(int n)
{
	int sum{};
	{
		::fast_io::deque<::std::size_t> dq;
		for (int i = 0; i < n; ++i)
		{
			::std::size_t const v{static_cast<::std::size_t>(i * 3 + 1)};
			dq.push_back(v);
			sum += static_cast<int>(v);
		}
	}
	return sum;
}

__attribute__((export_name("wasm_churn")))
int wasm_churn(int n)
{
	int sum{};
	struct rec
	{
		int a;
		int b;
		int c;
	};
	for (int i = 0; i < n; ++i)
	{
		rec r{};
		r.a = i;
		r.b = i + i;
		r.c = (i * 3) % 1024;
		sum += r.a + r.b + r.c;
	}
	return sum;
}

}

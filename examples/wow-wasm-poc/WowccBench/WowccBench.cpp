#include <cstddef>
#include <cstdint>

#include <fast_io_dsal/deque.h>
#include <fast_io_dsal/list.h>
#include <fast_io_dsal/str_btree_map.h>
#include <fast_io_dsal/str_swiss_map.h>
#include <fast_io_dsal/vector.h>

namespace
{

using vec_type = ::fast_io::vector<::std::size_t>;
alignas(vec_type) ::std::uint_least8_t vec_storage[sizeof(vec_type)];
vec_type *vec_ptr{};
using deq_type = ::fast_io::deque<::std::size_t>;
alignas(deq_type) ::std::uint_least8_t deq_storage[sizeof(deq_type)];
deq_type *deq_ptr{};
using list_type = ::fast_io::list<::std::size_t>;
alignas(list_type) ::std::uint_least8_t list_storage[sizeof(list_type)];
list_type *list_ptr{};

inline constexpr ::std::size_t str_map_n{1024};
inline constexpr ::std::size_t str_map_key_len{17};
using str_map_type = ::fast_io::str_swiss_map<::std::size_t>;
alignas(str_map_type) ::std::uint_least8_t str_map_storage[sizeof(str_map_type)];
str_map_type *str_map_ptr{};
using btree_map_type = ::fast_io::str_btree_map<::std::size_t>;
alignas(btree_map_type) ::std::uint_least8_t btree_map_storage[sizeof(btree_map_type)];
btree_map_type *btree_map_ptr{};
char str_map_keys[str_map_n][str_map_key_len];

inline void fill_str_map_key(::std::size_t index, char *out) noexcept
{
	out[0] = 'k';
	for (::std::size_t d{}; d != 16; ++d)
	{
		out[16 - d] = static_cast<char>("0123456789abcdef"[index & 0xfu]);
		index >>= 4u;
	}
}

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

__attribute__((export_name("deque_segment_sum_values")))
::std::int_least32_t deque_segment_sum_values()
{
	::std::size_t sum{};
	for (::std::size_t i{}, segs{deq_ptr->segments_count()}; i != segs; ++i)
	{
		for (auto const e : deq_ptr->const_nth_segment(i))
		{
			sum += e;
		}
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

__attribute__((export_name("list_reset")))
::std::int_least32_t list_reset()
{
	if (list_ptr != nullptr)
	{
		list_ptr->~list_type();
		list_ptr = nullptr;
	}
	list_ptr = new (static_cast<void *>(list_storage)) list_type();
	return 0;
}

__attribute__((export_name("list_push_values")))
::std::size_t list_push_values(::std::size_t n)
{
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		list_ptr->push_back(i);
	}
	return n;
}

__attribute__((export_name("list_sum_values")))
::std::int_least32_t list_sum_values()
{
	::std::size_t sum{};
	for (auto const e : *list_ptr)
	{
		sum += e;
	}
	return static_cast<::std::int_least32_t>(sum);
}

__attribute__((export_name("swiss_fill_keys")))
::std::int_least32_t swiss_fill_keys()
{
	for (::std::size_t i{}; i != str_map_n; ++i)
	{
		fill_str_map_key(i, str_map_keys[i]);
	}
	return static_cast<::std::int_least32_t>(str_map_n);
}

__attribute__((export_name("swiss_reset")))
::std::int_least32_t swiss_reset()
{
	if (str_map_ptr != nullptr)
	{
		str_map_ptr->~str_map_type();
		str_map_ptr = nullptr;
	}
	str_map_ptr = new (static_cast<void *>(str_map_storage)) str_map_type();
	return 0;
}

__attribute__((export_name("swiss_insert")))
::std::int_least32_t swiss_insert()
{
	::std::size_t inserted{};
	for (::std::size_t i{}; i != str_map_n; ++i)
	{
		auto const result{
			str_map_ptr->insert_key(::fast_io::string_view{str_map_keys[i], str_map_key_len}, i)};
		inserted += result.inserted ? 1u : 0u;
	}
	return static_cast<::std::int_least32_t>(inserted);
}

__attribute__((export_name("swiss_contains")))
::std::int_least32_t swiss_contains()
{
	::std::size_t count{};
	for (::std::size_t i{}; i != str_map_n; ++i)
	{
		count += static_cast<::std::size_t>(
			str_map_ptr->contains(::fast_io::string_view{str_map_keys[i], str_map_key_len}));
	}
	return static_cast<::std::int_least32_t>(count);
}

__attribute__((export_name("swiss_iter_sum")))
::std::int_least32_t swiss_iter_sum()
{
	::std::size_t total{};
	for (auto const &e : *str_map_ptr)
	{
		total += e.mapped() + e.key().size();
	}
	return static_cast<::std::int_least32_t>(total);
}

__attribute__((export_name("swiss_reverse_sum")))
::std::int_least32_t swiss_reverse_sum()
{
	::std::size_t total{};
	auto it{str_map_ptr->rbegin()};
	auto const last{str_map_ptr->rend()};
	for (; it != last; ++it)
	{
		auto const &e{*it};
		total += e.mapped() + e.key().size();
	}
	return static_cast<::std::int_least32_t>(total);
}

__attribute__((export_name("btree_fill_keys")))
::std::int_least32_t btree_fill_keys()
{
	for (::std::size_t i{}; i != str_map_n; ++i)
	{
		fill_str_map_key(i, str_map_keys[i]);
	}
	return static_cast<::std::int_least32_t>(str_map_n);
}

__attribute__((export_name("btree_reset")))
::std::int_least32_t btree_reset()
{
	if (btree_map_ptr != nullptr)
	{
		btree_map_ptr->~btree_map_type();
		btree_map_ptr = nullptr;
	}
	btree_map_ptr = new (static_cast<void *>(btree_map_storage)) btree_map_type();
	return 0;
}

__attribute__((export_name("btree_insert")))
::std::int_least32_t btree_insert()
{
	::std::size_t inserted{};
	for (::std::size_t i{}; i != str_map_n; ++i)
	{
		inserted += static_cast<::std::size_t>(
			btree_map_ptr->insert_key(::fast_io::string_view{str_map_keys[i], str_map_key_len}, i));
	}
	return static_cast<::std::int_least32_t>(inserted);
}

__attribute__((export_name("btree_contains")))
::std::int_least32_t btree_contains()
{
	::std::size_t count{};
	for (::std::size_t i{}; i != str_map_n; ++i)
	{
		count += static_cast<::std::size_t>(
			btree_map_ptr->contains(::fast_io::string_view{str_map_keys[i], str_map_key_len}));
	}
	return static_cast<::std::int_least32_t>(count);
}

__attribute__((export_name("btree_iter_sum")))
::std::int_least32_t btree_iter_sum()
{
	::std::size_t total{};
	for (auto const &e : *btree_map_ptr)
	{
		total += e.mapped() + e.key().size();
	}
	return static_cast<::std::int_least32_t>(total);
}

__attribute__((export_name("btree_reverse_sum")))
::std::int_least32_t btree_reverse_sum()
{
	::std::size_t total{};
	auto it{btree_map_ptr->rbegin()};
	auto const last{btree_map_ptr->rend()};
	for (; it != last; ++it)
	{
		auto const &e{*it};
		total += e.mapped() + e.key().size();
	}
	return static_cast<::std::int_least32_t>(total);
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

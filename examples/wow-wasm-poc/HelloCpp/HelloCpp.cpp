#include <cstddef>
#include <cstdint>

namespace
{

char const hello_message[] = "Hello from C++ via wasm -> wowcc -> WoW Lua!";

} // namespace

extern "C"
{

__attribute__((export_name("hello")))
::std::int_least32_t hello(::std::int_least32_t x)
{
	return static_cast<::std::int_least32_t>(x * 3 + 7);
}

__attribute__((export_name("checksum")))
::std::int_least32_t checksum(::std::uint_least32_t seed)
{
	::std::uint_least32_t x = seed;
	for (::std::size_t i{}; i != 16; ++i)
	{
		x = x * 1664525u + 1013904223u;
		x ^= x >> 7;
	}
	return static_cast<::std::int_least32_t>(x);
}

__attribute__((export_name("message_ptr")))
::std::size_t message_ptr()
{
	return reinterpret_cast<::std::size_t>(hello_message);
}

__attribute__((export_name("message_len")))
::std::size_t message_len()
{
	return sizeof(hello_message) - 1;
}

__attribute__((export_name("sum_i32")))
::std::int_least32_t sum_i32(::std::size_t addr, ::std::size_t n)
{
	::std::int_least32_t const *p = reinterpret_cast<::std::int_least32_t const *>(addr);
	::std::uint_least32_t s{};
	for (::std::size_t i{}, count{n}; i != count; ++i)
	{
		s += static_cast<::std::uint_least32_t>(p[i]);
	}
	return static_cast<::std::int_least32_t>(s);
}

}

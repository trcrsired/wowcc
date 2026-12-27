namespace
{

char const hello_message[] = "Hello from C++ via wasm -> wowcc -> WoW Lua!";

} // namespace

extern "C"
{

__attribute__((export_name("hello")))
int hello(int x)
{
	return x * 3 + 7;
}

__attribute__((export_name("checksum")))
int checksum(int seed)
{
	unsigned x = static_cast<unsigned>(seed);
	for (int i = 0; i < 16; ++i)
	{
		x = x * 1664525u + 1013904223u;
		x ^= x >> 7;
	}
	return static_cast<int>(x);
}

__attribute__((export_name("message_ptr")))
int message_ptr()
{
	return static_cast<int>(reinterpret_cast<unsigned long>(hello_message));
}

__attribute__((export_name("message_len")))
int message_len()
{
	return static_cast<int>(sizeof(hello_message) - 1);
}

__attribute__((export_name("sum_i32")))
int sum_i32(int addr, int n)
{
	int const *p = reinterpret_cast<int const *>(static_cast<unsigned long>(addr));
	int s = 0;
	for (int i = 0; i < n; ++i)
	{
		s += p[i];
	}
	return s;
}

}

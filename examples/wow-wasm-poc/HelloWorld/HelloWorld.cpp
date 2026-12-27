#include <fast_io.h>

extern "C" void _start() noexcept try
{
	::fast_io::io::print(::fast_io::out(), "Hello World\n");
}
catch throws(::std::error)
{
}

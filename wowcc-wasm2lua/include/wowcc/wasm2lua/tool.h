#pragma once

#include <fast_io_dsal/string_view.h>
#include <fast_io_dsal/vector.h>

namespace wowcc::wasm2lua
{
int tool_main(::fast_io::cstring_view program,
			  ::fast_io::vector<::fast_io::cstring_view> const &args) throws;
}

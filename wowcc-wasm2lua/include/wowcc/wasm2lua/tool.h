#pragma once

#include <cstddef>
#include <cstdint>

import fast_io;

namespace wowcc::wasm2lua
{
int tool_main(::fast_io::cstring_view program,
			  ::fast_io::vector<::fast_io::cstring_view> const &args) throws;
}

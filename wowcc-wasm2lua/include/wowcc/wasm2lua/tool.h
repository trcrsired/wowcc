#pragma once

namespace wowcc::wasm2lua
{

// Entry point for the wasm2lua tool. argv[0] is the tool name
// ("wowcc-wasm2lua" or "--wasm2lua"); arguments start at argv[1].
int tool_main(int argc, char **argv) throws;

} // namespace wowcc::wasm2lua

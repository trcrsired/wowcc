cmake_minimum_required(VERSION 3.25)

project(wowcc VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(WOWCC_ENABLE_HERBCEPTIONS "Build with Herbceptions (-fherbceptions)" ON)
option(WOWCC_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(WOWCC_BUILD_TESTS "Build tests" ON)

# fast_io is the only external dependency. Default to the documented checkout
# path; allow an explicit override for other machines/toolchains.
set(WOWCC_FAST_IO_INCLUDE_DIR "$ENV{HOME}/libraries/fast_io/include"
	CACHE PATH "fast_io include directory")
if(NOT EXISTS "${WOWCC_FAST_IO_INCLUDE_DIR}/fast_io.h")
	message(FATAL_ERROR
		"fast_io not found at '${WOWCC_FAST_IO_INCLUDE_DIR}'. "
		"Set -DWOWCC_FAST_IO_INCLUDE_DIR=/path/to/fast_io/include.")
endif()

# Tool names exposed as wowcc-<tool> symlinks, matching the dispatch table in
# src/main.cc. Keep this list in sync with docs/cli.md.
set(WOWCC_TOOL_ALIASES
	cc
	c++
	wasm2lua
	objdump
	readobj
	readelf
	c++filt
	nm
	ar
	ranlib
	strip
	size
	strings
	addr2line
	symbolizer
	dwarfdump
	objcopy
	as
	ld
	stubify
	CACHE STRING "Semicolon-separated list of wowcc-<tool> aliases to install")

add_subdirectory(wowcc-wasm2lua)

add_executable(wowcc
	src/main.cc
)

target_link_libraries(wowcc PRIVATE
	wowcc-wasm2lua
	herbceptions
)

target_include_directories(wowcc PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_include_directories(wowcc SYSTEM PRIVATE
	"${WOWCC_FAST_IO_INCLUDE_DIR}"
)

target_compile_definitions(wowcc PRIVATE
	WOWCC_VERSION="${PROJECT_VERSION}"
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
	target_compile_options(wowcc PRIVATE
		-Wall
		-Wextra
		-Wpedantic
		-Wmisleading-indentation
		-Wunused
		-Wuninitialized
		-Wshadow
		-Wconversion
		-fno-exceptions
	)
	if(WOWCC_WARNINGS_AS_ERRORS)
		target_compile_options(wowcc PRIVATE -Werror)
	endif()
endif()

if(WOWCC_ENABLE_HERBCEPTIONS)
	if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
		target_compile_options(wowcc PRIVATE -fherbceptions)
	else()
		message(FATAL_ERROR
			"Herbceptions are required; use a compiler that supports "
			"-fherbceptions or set WOWCC_ENABLE_HERBCEPTIONS=OFF explicitly.")
	endif()
endif()

if(WOWCC_BUILD_TESTS)
	enable_testing()
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
		add_subdirectory(tests)
	endif()
endif()

install(TARGETS wowcc
	RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

# BusyBox-style aliases: wowcc-cc, wowcc-c++, wowcc-wasm2lua, wowcc-objdump.
# Symlinks on platforms with symlink support (probed by create_symlink), copies
# on Windows/where symlinks are unavailable.
foreach(tool_name IN LISTS WOWCC_TOOL_ALIASES)
	set(alias_name "wowcc-${tool_name}")
	install(CODE "
		set(_wowcc_bindir \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
		if(WIN32)
			execute_process(
				COMMAND \"\${CMAKE_COMMAND}\" -E copy_if_different
					\"\${_wowcc_bindir}/wowcc.exe\"
					\"\${_wowcc_bindir}/${alias_name}.exe\")
		else()
			execute_process(
				COMMAND \"\${CMAKE_COMMAND}\" -E create_symlink
					wowcc \"\${_wowcc_bindir}/${alias_name}\")
		endif()
	")
endforeach()

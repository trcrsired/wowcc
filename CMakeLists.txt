cmake_minimum_required(VERSION 3.25)

project(wowcc VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CheckCXXCompilerFlag)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

check_cxx_compiler_flag("-fherbceptions" WOWCC_COMPILER_HAS_HERBCEPTIONS)
if(NOT WOWCC_COMPILER_HAS_HERBCEPTIONS)
	message(FATAL_ERROR
		"wowcc requires a compiler with Herbceptions support (-fherbceptions); "
		"refusing to build with ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}.")
endif()

option(WOWCC_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(WOWCC_BUILD_TESTS "Build tests" ON)

# Default release-style build: optimize, use ThinLTO, strip the final binary,
# and ban legacy C++ runtime metadata/unwinding as in GCC/LLVM builds.
set(WOWCC_RELEASE_COMPILE_FLAGS
	-O3
	-flto=thin
	-fherbceptions
	-fno-exceptions
	-fno-rtti
	-fno-unwind-tables
	-fno-asynchronous-unwind-tables
	-fno-ident
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
	add_compile_options(${WOWCC_RELEASE_COMPILE_FLAGS})
	add_link_options(
		-flto=thin
		-s
	)
endif()

# fast_io is the only external dependency. Default to the documented checkout
# path; allow an explicit override for other machines/toolchains.
set(WOWCC_FAST_IO_INCLUDE_DIR "$ENV{HOME}/libraries/fast_io/include"
	CACHE PATH "fast_io include directory")
if(NOT EXISTS "${WOWCC_FAST_IO_INCLUDE_DIR}/fast_io.h")
	message(FATAL_ERROR
		"fast_io not found at '${WOWCC_FAST_IO_INCLUDE_DIR}'. "
		"Set -DWOWCC_FAST_IO_INCLUDE_DIR=/path/to/fast_io/include.")
endif()

get_filename_component(WOWCC_FAST_IO_ROOT "${WOWCC_FAST_IO_INCLUDE_DIR}" DIRECTORY)
set(WOWCC_FAST_IO_MODULE "${WOWCC_FAST_IO_ROOT}/share/fast_io/fast_io.cppm"
	CACHE FILEPATH "fast_io module interface unit")
if(NOT EXISTS "${WOWCC_FAST_IO_MODULE}")
	message(FATAL_ERROR
		"fast_io module source not found at '${WOWCC_FAST_IO_MODULE}'.")
endif()

# Build fast_io as a module first; all project translation units consume the
# resulting BMI via `import fast_io;`.
set(WOWCC_FAST_IO_BMI "${CMAKE_CURRENT_BINARY_DIR}/fast_io.pcm")
file(GLOB_RECURSE WOWCC_FAST_IO_MODULE_DEPENDS CONFIGURE_DEPENDS
	"${WOWCC_FAST_IO_ROOT}/include/*.h"
	"${WOWCC_FAST_IO_ROOT}/share/fast_io/*.cppm"
	"${WOWCC_FAST_IO_ROOT}/share/fast_io/fast_io_inc/*.inc")
list(APPEND WOWCC_FAST_IO_MODULE_DEPENDS "${WOWCC_FAST_IO_MODULE}")
separate_arguments(_wowcc_cxx_flags NATIVE_COMMAND "${CMAKE_CXX_FLAGS}")
add_custom_command(
	OUTPUT "${WOWCC_FAST_IO_BMI}"
	COMMAND "${CMAKE_CXX_COMPILER}" ${_wowcc_cxx_flags}
		${WOWCC_RELEASE_COMPILE_FLAGS}
		"-I${WOWCC_FAST_IO_INCLUDE_DIR}"
		--precompile -x c++-module "${WOWCC_FAST_IO_MODULE}"
		-o "${WOWCC_FAST_IO_BMI}"
	DEPENDS ${WOWCC_FAST_IO_MODULE_DEPENDS}
	COMMENT "Precompiling fast_io module"
	VERBATIM
)
add_custom_target(fast_io_module DEPENDS "${WOWCC_FAST_IO_BMI}")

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
add_dependencies(wowcc fast_io_module)
target_compile_options(wowcc PRIVATE "-fmodule-file=fast_io=${WOWCC_FAST_IO_BMI}")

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
	)
	if(WOWCC_WARNINGS_AS_ERRORS)
		target_compile_options(wowcc PRIVATE -Werror)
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

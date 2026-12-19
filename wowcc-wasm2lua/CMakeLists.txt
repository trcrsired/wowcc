add_library(wowcc-wasm2lua STATIC
	src/parser.cpp
	src/validate.cpp
	src/emitter.cpp
	src/tool.cpp
)
target_include_directories(wowcc-wasm2lua
	PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
	PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_features(wowcc-wasm2lua PUBLIC cxx_std_26)
add_dependencies(wowcc-wasm2lua fast_io_module)
target_compile_options(wowcc-wasm2lua PRIVATE "-fmodule-file=fast_io=${WOWCC_FAST_IO_BMI}")
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
	target_compile_options(wowcc-wasm2lua PRIVATE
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
		target_compile_options(wowcc-wasm2lua PRIVATE -Werror)
	endif()
endif()

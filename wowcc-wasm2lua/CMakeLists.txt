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
target_include_directories(wowcc-wasm2lua SYSTEM PRIVATE "${WOWCC_FAST_IO_INCLUDE_DIR}")
target_compile_features(wowcc-wasm2lua PUBLIC cxx_std_26)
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
	if(WOWCC_ENABLE_HERBCEPTIONS)
		target_compile_options(wowcc-wasm2lua PRIVATE -fherbceptions)
	endif()
	target_compile_options(wowcc-wasm2lua PRIVATE -fno-exceptions)
endif()

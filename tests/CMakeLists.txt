set(WOWCC_TEST_FIXTURES
	add
	ctrl
	loops
	fp
	memtest
	wide
	bulk
	bulkdrop
	imp
	tbl
	gmisc
	start
	impglobal
	multival
	blockmv
	memimp
	tblimp
)

set(_compile_tests)
set(_strip_compile_tests)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/strip")

foreach(fixture IN LISTS WOWCC_TEST_FIXTURES)
	set(_out "${CMAKE_CURRENT_BINARY_DIR}/${fixture}.lua")
	add_test(NAME wasm2lua_compile_${fixture}
		COMMAND $<TARGET_FILE:wowcc> --wasm2lua --target=vanillalua-wow
			"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/${fixture}.wasm"
			-o "${_out}" -O2)
	list(APPEND _compile_tests wasm2lua_compile_${fixture})
	set(_strip_out "${CMAKE_CURRENT_BINARY_DIR}/strip/${fixture}.lua")
	add_test(NAME wasm2lua_compile_strip_${fixture}
		COMMAND $<TARGET_FILE:wowcc> --wasm2lua --target=vanillalua-wow
			-s "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/${fixture}.wasm"
			-o "${_strip_out}" -O2)
	list(APPEND _strip_compile_tests wasm2lua_compile_strip_${fixture})
endforeach()

add_test(NAME wasm2lua_reject_bad
	COMMAND $<TARGET_FILE:wowcc> --wasm2lua --target=vanillalua-wow
		"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/bad.wasm"
		-o "${CMAKE_CURRENT_BINARY_DIR}/bad.lua")
set_tests_properties(wasm2lua_reject_bad PROPERTIES WILL_FAIL TRUE)

find_program(WOWCC_LUA NAMES lua5.1 luajit lua)
if(WOWCC_LUA)
	add_test(NAME wasm2lua_runtime
		COMMAND "${WOWCC_LUA}" "${CMAKE_CURRENT_SOURCE_DIR}/check.lua")
	set_tests_properties(wasm2lua_runtime PROPERTIES
		WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
		DEPENDS "${_compile_tests}")
	add_test(NAME wasm2lua_runtime_strip
		COMMAND "${WOWCC_LUA}" "${CMAKE_CURRENT_SOURCE_DIR}/check.lua")
	set_tests_properties(wasm2lua_runtime_strip PROPERTIES
		WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
		ENVIRONMENT "WOWCC_LUA_PREFIX=strip/"
		DEPENDS "${_strip_compile_tests}")
else()
	message(STATUS "No Lua interpreter found; skipping wasm2lua runtime tests")
endif()

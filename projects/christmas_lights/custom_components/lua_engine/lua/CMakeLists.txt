file(GLOB LUA_SOURCES "*.c")
idf_component_register(
    SRCS ${LUA_SOURCES}
    INCLUDE_DIRS "."
)
target_compile_definitions(${COMPONENT_LIB} PUBLIC LUA_32BITS)
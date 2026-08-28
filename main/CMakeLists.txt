idf_component_register(
    SRCS
        "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        app_api          # manifest API headers (resolved from the base symbol table)
)

# -fno-common: give each global a real definition so symbol resolution against
# the base firmware's table is unambiguous when the .so is loaded.
target_compile_options(${COMPONENT_LIB} PRIVATE "-fno-common")

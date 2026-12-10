# Writes a C source that defines a file's bytes as an array.
#
#   cmake -DINPUT=file -DOUTPUT=out.c -DSYMBOL=name -P scripts/embed_file.cmake
#
# defines `const unsigned char name[]` and `const size_t name_size`.
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" hex_length)
math(EXPR size "${hex_length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
# 32 bytes per line: some compilers limit the length of a source line.
string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" bytes "${bytes}")
file(WRITE "${OUTPUT}.tmp"
    "/* Generated from ${INPUT} by scripts/embed_file.cmake - do not edit. */\n"
    "#include <stddef.h>\n"
    "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
    "extern const unsigned char ${SYMBOL}[];\n"
    "extern const size_t ${SYMBOL}_size;\n"
    "const unsigned char ${SYMBOL}[] = {\n${bytes}\n};\n"
    "const size_t ${SYMBOL}_size = ${size};\n"
    "#ifdef __cplusplus\n}\n#endif\n")
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")

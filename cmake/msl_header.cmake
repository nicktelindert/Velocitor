# Wraps generated Metal source in a C-string header for TV_ENABLE_MSL_SHADERS:
#   cmake -DMSL_IN=<shader.metal> -DMSL_OUT=<shader_msl.h> -DSYMBOL=<symbol> -P msl_header.cmake
file(READ "${MSL_IN}" code)
string(REPLACE "\\" "\\\\" code "${code}")
string(REPLACE "\"" "\\\"" code "${code}")
string(REPLACE "\n" "\\n\"\n\"" code "${code}")
file(WRITE "${MSL_OUT}"
    "/* Generated from ${MSL_IN} by cmake/msl_header.cmake; do not edit. */\n"
    "static const char ${SYMBOL}[] =\n\"${code}\";\n")

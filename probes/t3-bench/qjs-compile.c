// Linux: compile a classic script to QuickJS bytecode with the same QuickJS
// source and BigInt limb size as the console build.  qjs-compile IN OUT
#include <stdio.h>
#include <stdlib.h>
#include "quickjs.h"

int main(int argc, char **argv)
{
    if (argc != 3) return fprintf(stderr, "usage: qjs-compile IN.js OUT.qbc\n"), 2;
    FILE *in = fopen(argv[1], "rb");
    if (!in) return perror(argv[1]), 1;
    fseek(in, 0, SEEK_END);
    long length = ftell(in);
    rewind(in);
    char *source = malloc(length + 1);
    if (fread(source, 1, length, in) != (size_t)length) return perror(argv[1]), 1;
    source[length] = 0;
    fclose(in);

    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue function = JS_Eval(ctx, source, length, "workload.js",
                               JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(function)) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        fprintf(stderr, "%s\n", text ? text : "compile error");
        return 1;
    }
    size_t size;
    uint8_t *bytecode = JS_WriteObject(ctx, &size, function, JS_WRITE_OBJ_BYTECODE);
    FILE *out = fopen(argv[2], "wb");
    if (!bytecode || !out || fwrite(bytecode, 1, size, out) != size || fclose(out))
        return perror(argv[2]), 1;
    return 0;
}

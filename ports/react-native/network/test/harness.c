// A console host for the network checks: upstream's QuickJS runtime with
// this port's network module, driven like the app's frame loop.
// harness <bundle.js>: exits 0 when the bundle reports no failures.
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include "js-runtime.h"
#include "network.h"

static int exitCode = -1;

static JSValue js_finish(JSContext *context, JSValueConst self, int argc, JSValueConst *argv)
{
    JS_ToInt32(context, &exitCode, argv[0]);
    return JS_UNDEFINED;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 2;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *bundle = malloc(size + 1);
    fread(bundle, 1, size, file);
    bundle[size] = 0;
    fclose(file);
    setvbuf(stdout, NULL, _IONBF, 0);

    JsRuntime *runtime = js_runtime_create((JsRuntimeOptions){256u * 1024 * 1024, 1024u * 1024});
    JSContext *context = js_runtime_context(runtime);
    rnx_network_install(context);
    js_runtime_register_function(runtime, "__test", "finish", js_finish, 1);
    if (!js_runtime_eval(runtime, bundle, size, "network-test.js")) return 2;
    free(bundle);
    double startMs = js_runtime_now();
    while (exitCode < 0 && js_runtime_now() - startMs < 120000) {
        rnx_network_tick(context);
        js_runtime_tick(runtime, js_runtime_now());
        Sleep(4);
    }
    if (exitCode < 0) printf("FAIL timed out\n");
    return exitCode < 0 ? 3 : exitCode;
}

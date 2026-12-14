#!/usr/bin/env bash
# Keep upstream's scheduler, console and MessageChannel. JSC drains its own
# promise jobs at the outermost API return and doesn't read QuickJS bytecode.
set -eu
runtime=native/js/js-runtime.c
sed -i '
  /  JSRuntime\* engine;/d
  /^} JsTask;$/,/^} JsRejection;$/ { /^} JsTask;$/!d; }
  /  JsRejection\* rejections;/,+2d
  /static void print_write(/,/^}/d
  /  if (!JS_IsString(value)) {/,/^  }/d
  /static void report_rejections(/,/^}/d
  /void js_runtime_run_jobs(/,/^}/d
  /static void track_rejection(/,/^}/d
  /  js_runtime_run_jobs(runtime);/d
  /static JSValue microtask_run(/,/^}/d
  /static JSValue global_queue_microtask(/,/^}/d
  /JS_CFUNC_DEF("queueMicrotask"/d
  /static JSValue eval_source(/,/^}/d
  s/eval_source(runtime, source, length, fileName, 0)/jsc_eval(runtime->context, source, length, fileName)/
  /uint8_t\* js_runtime_compile(/,/^}/d
  /bool js_runtime_eval_bytecode(/,/^}/d
  s/JS_Call(runtime->context, function, JS_UNDEFINED,/JS_Call(runtime->context, function, JS_NewUndefined(runtime->context),/
  s/ \&\& !JS_IsJobPending(runtime->engine)//
  /runtime->engine = JS_NewRuntime();/d
  s/JS_NewContext(runtime->engine)/jsc_create(runtime)/
  /  JS_SetMaxStackSize(/,/  JS_SetHostPromiseRejectionTracker(/d
  /  for (int index = 0; index < runtime->rejectionCount;/,/^  }/d
  /  free(runtime->rejections);/d
  /  JS_FreeRuntime(/d
  /  settle(runtime, JS_Call(context, task.function/a\  JS_FreeValue(context, frameTime);
' "$runtime"
grep -q 'jsc_create(runtime)' "$runtime"
grep -q 'jsc_eval(runtime->context' "$runtime"
